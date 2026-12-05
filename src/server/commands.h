#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

#include "server/resp.h"
#include "stratakv/db.h"

namespace stratakv::server {

// Contadores del servidor que aparecen en INFO.
struct ServerCounters {
  std::atomic<std::uint64_t> connections_total{0};
  std::atomic<std::uint64_t> connections_current{0};
  std::atomic<std::uint64_t> connections_rejected{0};
  std::atomic<std::uint64_t> commands{0};
  std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
};

// Ejecuta un comando y devuelve la respuesta ya codificada en RESP. No sabe
// nada de sockets, así se prueba directo.
//
// Comandos: PING, ECHO, GET, SET, DEL, EXISTS, MGET, MSET, RANGE, INFO,
// STRATA.FLUSH, COMMAND, QUIT.
class CommandHandler {
 public:
  CommandHandler(DB* db, ServerCounters* counters, bool sync_writes)
      : db_(db), counters_(counters), sync_writes_(sync_writes) {}

  // *close queda en true si el cliente pidió cerrar (QUIT).
  std::string Execute(const resp::Command& cmd, bool* close);

  // Máximo de pares que devuelve RANGE sin LIMIT y tope de LIMIT.
  static constexpr std::size_t kDefaultRangeLimit = 100;
  static constexpr std::size_t kMaxRangeLimit = 10000;

 private:
  std::string Get(const resp::Command& cmd);
  std::string Set(const resp::Command& cmd);
  std::string Del(const resp::Command& cmd);
  std::string Exists(const resp::Command& cmd);
  std::string MGet(const resp::Command& cmd);
  std::string MSet(const resp::Command& cmd);
  std::string Range(const resp::Command& cmd);
  std::string Info();

  [[nodiscard]] WriteOptions Wo() const {
    WriteOptions o;
    o.sync = sync_writes_;
    return o;
  }

  DB* db_;
  ServerCounters* counters_;
  bool sync_writes_;
};

}  // namespace stratakv::server
