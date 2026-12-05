#include "server/server.h"

namespace stratakv::server {

Server::Server(DB* db, ServerOptions options) : db_(db), options_(std::move(options)) {}

Server::~Server() { Stop(); }

Status Server::Start() {
  if (Status s = net::Socket::Listen(options_.host, options_.port, &listener_); !s.ok()) return s;
  port_ = listener_.LocalPort();
  accept_thread_ = std::thread([this] { AcceptLoop(); });
  return Status::Ok();
}

void Server::Stop() {
  if (stopping_.exchange(true)) return;
  // El hilo de aceptación revisa stopping_ cada 100 ms; el socket se cierra
  // recién cuando ese hilo terminó, para no tocar el descriptor bajo sus pies.
  if (accept_thread_.joinable()) accept_thread_.join();
  listener_.Close();

  std::list<std::unique_ptr<Connection>> conns;
  {
    std::lock_guard lock(mu_);
    conns.swap(connections_);
  }
  for (auto& c : conns) c->socket.Shutdown();  // despierta los recv bloqueados
  for (auto& c : conns) {
    if (c->thread.joinable()) c->thread.join();
  }
}

void Server::ReapFinished() {
  std::list<std::unique_ptr<Connection>> done;
  {
    std::lock_guard lock(mu_);
    for (auto it = connections_.begin(); it != connections_.end();) {
      if ((*it)->finished) {
        done.push_back(std::move(*it));
        it = connections_.erase(it);
      } else {
        ++it;
      }
    }
  }
  for (auto& c : done) c->thread.join();
}

void Server::AcceptLoop() {
  while (!stopping_) {
    if (!listener_.WaitReadable(100)) continue;
    net::Socket client;
    if (!listener_.Accept(&client).ok()) {
      if (stopping_) return;
      continue;
    }
    ReapFinished();
    if (counters_.connections_current.load() >= options_.max_connections) {
      ++counters_.connections_rejected;
      (void)client.SendAll(resp::Error("ERR demasiadas conexiones"));
      continue;
    }
    ++counters_.connections_total;
    ++counters_.connections_current;
    auto conn = std::make_unique<Connection>();
    conn->socket = std::move(client);
    Connection* raw = conn.get();
    std::lock_guard lock(mu_);
    if (stopping_) {
      --counters_.connections_current;
      return;
    }
    connections_.push_back(std::move(conn));
    raw->thread = std::thread([this, raw] { Serve(raw); });
  }
}

void Server::Serve(Connection* conn) {
  CommandHandler handler(db_, &counters_, options_.sync_writes);
  resp::Parser parser;
  std::string buf(std::size_t{16} * 1024, '\0');
  std::string out;
  bool close = false;

  while (!close && !stopping_) {
    std::size_t got = 0;
    if (!conn->socket.Recv(buf.data(), buf.size(), &got).ok() || got == 0) break;
    parser.Feed(std::string_view(buf.data(), got));

    // Varios comandos pueden llegar juntos (pipelining): se responden todos
    // en un solo envío.
    out.clear();
    while (auto cmd = parser.Next()) {
      out += handler.Execute(*cmd, &close);
      if (close) break;
    }
    if (!parser.error().empty()) {
      out += resp::Error("ERR protocolo: " + parser.error());
      close = true;
    }
    if (!out.empty() && !conn->socket.SendAll(out).ok()) break;
  }
  conn->socket.Shutdown();
  --counters_.connections_current;
  conn->finished = true;
}

}  // namespace stratakv::server
