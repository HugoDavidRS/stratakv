#pragma once

// Envoltura mínima y portable de sockets TCP (BSD en Linux/macOS, Winsock en
// Windows), con RAII para no filtrar descriptores.

#include <cstdint>
#include <string>
#include <string_view>

#include "stratakv/status.h"

namespace stratakv::net {

#ifdef _WIN32
using NativeSocket = std::uintptr_t;
#else
using NativeSocket = int;
#endif

// Inicializa Winsock una sola vez; en POSIX además ignora SIGPIPE para que
// escribir en un socket cerrado devuelva error en vez de matar el proceso.
void Init();

class Socket {
 public:
  Socket() = default;
  explicit Socket(NativeSocket fd) : fd_(fd) {}
  Socket(Socket&& other) noexcept;
  Socket& operator=(Socket&& other) noexcept;
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  ~Socket() { Close(); }

  // Escucha en host:port. port 0 elige uno libre (útil en pruebas).
  [[nodiscard]] static Status Listen(const std::string& host, std::uint16_t port, Socket* out);
  [[nodiscard]] static Status Connect(const std::string& host, std::uint16_t port, Socket* out);

  [[nodiscard]] Status Accept(Socket* client) const;
  // Espera hasta timeout_ms a que haya datos (o una conexión) para leer.
  [[nodiscard]] bool WaitReadable(int timeout_ms) const;
  // Lee lo que haya disponible (hasta n bytes). *got == 0 significa que el
  // otro extremo cerró.
  [[nodiscard]] Status Recv(char* buf, std::size_t n, std::size_t* got) const;
  [[nodiscard]] Status SendAll(std::string_view data) const;

  // Despierta a quien esté bloqueado en Accept o Recv sobre este socket.
  void Shutdown() const;
  void Close();
  void SetNoDelay() const;

  [[nodiscard]] bool valid() const;
  [[nodiscard]] std::uint16_t LocalPort() const;
  [[nodiscard]] std::string PeerAddress() const;

 private:
  NativeSocket fd_ = kInvalid;
#ifdef _WIN32
  static constexpr NativeSocket kInvalid = ~static_cast<NativeSocket>(0);
#else
  static constexpr NativeSocket kInvalid = -1;
#endif
};

}  // namespace stratakv::net
