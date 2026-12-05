#include "server/commands.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>

namespace stratakv::server {
namespace {

std::string Upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

std::string WrongArgs(const std::string& name) {
  return resp::Error("ERR número de argumentos incorrecto para '" + name + "'");
}

std::string StorageError(const Status& s) { return resp::Error("ERR " + s.ToString()); }

}  // namespace

std::string CommandHandler::Execute(const resp::Command& cmd, bool* close) {
  *close = false;
  if (cmd.empty()) return resp::Error("ERR comando vacío");
  counters_->commands.fetch_add(1, std::memory_order_relaxed);
  const std::string name = Upper(cmd[0]);

  if (name == "PING") {
    if (cmd.size() == 1) return resp::SimpleString("PONG");
    if (cmd.size() == 2) return resp::Bulk(cmd[1]);
    return WrongArgs("ping");
  }
  if (name == "ECHO") return cmd.size() == 2 ? resp::Bulk(cmd[1]) : WrongArgs("echo");
  if (name == "GET") return Get(cmd);
  if (name == "SET") return Set(cmd);
  if (name == "DEL") return Del(cmd);
  if (name == "EXISTS") return Exists(cmd);
  if (name == "MGET") return MGet(cmd);
  if (name == "MSET") return MSet(cmd);
  if (name == "RANGE") return Range(cmd);
  if (name == "INFO") return Info();
  if (name == "STRATA.FLUSH") {
    const Status s = db_->Flush();
    return s.ok() ? resp::SimpleString("OK") : StorageError(s);
  }
  if (name == "COMMAND") {
    // redis-cli lo pide al conectarse para autocompletar; basta un arreglo vacío.
    return resp::ArrayHeader(0);
  }
  if (name == "QUIT") {
    *close = true;
    return resp::SimpleString("OK");
  }
  return resp::Error("ERR comando desconocido '" + cmd[0] + "'");
}

std::string CommandHandler::Get(const resp::Command& cmd) {
  if (cmd.size() != 2) return WrongArgs("get");
  std::string value;
  const Status s = db_->Get(ReadOptions{}, cmd[1], &value);
  if (s.IsNotFound()) return resp::NullBulk();
  if (!s.ok()) return StorageError(s);
  return resp::Bulk(value);
}

std::string CommandHandler::Set(const resp::Command& cmd) {
  if (cmd.size() != 3) {
    if (cmd.size() > 3) return resp::Error("ERR SET no admite opciones (EX, NX...) en stratakv");
    return WrongArgs("set");
  }
  const Status s = db_->Put(Wo(), cmd[1], cmd[2]);
  return s.ok() ? resp::SimpleString("OK") : StorageError(s);
}

std::string CommandHandler::Del(const resp::Command& cmd) {
  if (cmd.size() < 2) return WrongArgs("del");
  // Igual que Redis, responde cuántas claves existían. Leer y borrar no es
  // atómico frente a otros clientes; el borrado en sí sí lo es (un lote).
  WriteBatch batch;
  std::int64_t existed = 0;
  std::string ignored;
  for (std::size_t i = 1; i < cmd.size(); ++i) {
    const Status s = db_->Get(ReadOptions{}, cmd[i], &ignored);
    if (s.ok())
      ++existed;
    else if (!s.IsNotFound())
      return StorageError(s);
    batch.Delete(cmd[i]);
  }
  const Status s = db_->Write(Wo(), batch);
  return s.ok() ? resp::Integer(existed) : StorageError(s);
}

std::string CommandHandler::Exists(const resp::Command& cmd) {
  if (cmd.size() < 2) return WrongArgs("exists");
  std::int64_t count = 0;
  std::string ignored;
  for (std::size_t i = 1; i < cmd.size(); ++i) {
    const Status s = db_->Get(ReadOptions{}, cmd[i], &ignored);
    if (s.ok())
      ++count;
    else if (!s.IsNotFound())
      return StorageError(s);
  }
  return resp::Integer(count);
}

std::string CommandHandler::MGet(const resp::Command& cmd) {
  if (cmd.size() < 2) return WrongArgs("mget");
  std::string out = resp::ArrayHeader(cmd.size() - 1);
  std::string value;
  for (std::size_t i = 1; i < cmd.size(); ++i) {
    const Status s = db_->Get(ReadOptions{}, cmd[i], &value);
    out += s.ok() ? resp::Bulk(value) : resp::NullBulk();
  }
  return out;
}

std::string CommandHandler::MSet(const resp::Command& cmd) {
  if (cmd.size() < 3 || cmd.size() % 2 == 0) return WrongArgs("mset");
  WriteBatch batch;
  for (std::size_t i = 1; i + 1 < cmd.size(); i += 2) batch.Put(cmd[i], cmd[i + 1]);
  const Status s = db_->Write(Wo(), batch);
  return s.ok() ? resp::SimpleString("OK") : StorageError(s);
}

// RANGE inicio fin [LIMIT n]
// Devuelve [clave1, valor1, clave2, valor2, ...] con inicio <= clave < fin.
// "-" como inicio significa desde el principio y "+" como fin, hasta el final.
std::string CommandHandler::Range(const resp::Command& cmd) {
  if (cmd.size() != 3 && cmd.size() != 5) return WrongArgs("range");
  std::size_t limit = kDefaultRangeLimit;
  if (cmd.size() == 5) {
    if (Upper(cmd[3]) != "LIMIT") return resp::Error("ERR se esperaba LIMIT");
    const std::string& n = cmd[4];
    const auto [ptr, ec] = std::from_chars(n.data(), n.data() + n.size(), limit);
    if (ec != std::errc() || ptr != n.data() + n.size() || limit == 0) {
      return resp::Error("ERR LIMIT debe ser un entero positivo");
    }
    limit = std::min(limit, kMaxRangeLimit);
  }
  const bool from_start = cmd[1] == "-";
  const bool to_end = cmd[2] == "+";

  ReadOptions ro;
  ro.fill_cache = false;
  auto it = db_->NewIterator(ro);
  if (from_start) {
    it->SeekToFirst();
  } else {
    it->Seek(cmd[1]);
  }
  std::vector<std::string> items;
  for (; it->Valid() && items.size() < limit * 2; it->Next()) {
    if (!to_end && it->key() >= std::string_view(cmd[2])) break;
    items.emplace_back(it->key());
    items.emplace_back(it->value());
  }
  if (!it->status().ok()) return StorageError(it->status());
  return resp::Array(items);
}

std::string CommandHandler::Info() {
  const DbStats s = db_->GetStats();
  const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::steady_clock::now() - counters_->started)
                          .count();
  std::string out;
  auto line = [&out](const char* key, auto value) {
    out += key;
    out += ':';
    out += std::to_string(value);
    out += "\r\n";
  };
  out += "# Server\r\nversion:" STRATAKV_VERSION "\r\n";
  line("uptime_seconds", uptime);
  line("connected_clients", counters_->connections_current.load());
  line("total_connections", counters_->connections_total.load());
  line("rejected_connections", counters_->connections_rejected.load());
  line("total_commands", counters_->commands.load());

  out += "\r\n# Storage\r\n";
  line("writes", s.writes);
  line("memtable_bytes", s.memtable_bytes);
  line("flushes", s.flushes);
  line("compactions", s.compactions);
  line("trivial_moves", s.trivial_moves);
  line("write_stalls", s.write_stalls);
  char wa[32];
  std::snprintf(wa, sizeof(wa), "%.2f", s.WriteAmplification());
  out += "write_amplification:" + std::string(wa) + "\r\n";
  line("block_cache_hits", s.block_cache_hits);
  line("block_cache_misses", s.block_cache_misses);
  line("bloom_negatives", s.bloom_negatives);

  out += "\r\n# Levels\r\n";
  for (int l = 0; l < kNumLevels; ++l) {
    const auto i = static_cast<std::size_t>(l);
    out += "L" + std::to_string(l) + ":files=" + std::to_string(s.files_per_level[i]) +
           ",bytes=" + std::to_string(s.bytes_per_level[i]) + "\r\n";
  }
  return resp::Bulk(out);
}

}  // namespace stratakv::server
