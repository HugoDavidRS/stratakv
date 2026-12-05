#pragma once

#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "server/commands.h"
#include "server/socket.h"
#include "stratakv/db.h"

namespace stratakv::server {

struct ServerOptions {
  std::string host = "127.0.0.1";
  std::uint16_t port = 6380;
  std::size_t max_connections = 256;
  bool sync_writes = false;
};

// Servidor TCP que habla RESP. Usa un hilo por conexión: es simple, se
// depura fácil y alcanza para cientos de clientes; un bucle de eventos
// (epoll/IOCP) queda como mejora futura.
class Server {
 public:
  Server(DB* db, ServerOptions options);
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  [[nodiscard]] Status Start();
  // Deja de aceptar conexiones, cierra las abiertas y espera a sus hilos.
  void Stop();

  [[nodiscard]] std::uint16_t port() const { return port_; }
  [[nodiscard]] const ServerCounters& counters() const { return counters_; }

 private:
  struct Connection {
    net::Socket socket;
    std::thread thread;
    std::atomic<bool> finished{false};
  };

  void AcceptLoop();
  void Serve(Connection* conn);
  void ReapFinished();

  DB* db_;
  ServerOptions options_;
  ServerCounters counters_;
  net::Socket listener_;
  std::uint16_t port_ = 0;
  std::thread accept_thread_;
  std::atomic<bool> stopping_{false};

  std::mutex mu_;
  std::list<std::unique_ptr<Connection>> connections_;
};

}  // namespace stratakv::server
