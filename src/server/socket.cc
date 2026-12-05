#include "server/socket.h"

#include <cerrno>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#endif

namespace stratakv::net {
namespace {

#ifdef _WIN32
int LastError() { return WSAGetLastError(); }
std::string ErrorText(int err) {
  char buf[256] = {};
  FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                 static_cast<DWORD>(err), 0, buf, sizeof(buf), nullptr);
  return buf;
}
int CloseNative(NativeSocket fd) { return closesocket(static_cast<SOCKET>(fd)); }
#else
int LastError() { return errno; }
std::string ErrorText(int err) { return std::strerror(err); }
int CloseNative(NativeSocket fd) { return ::close(fd); }
#endif

Status NetError(const char* op) {
  const int err = LastError();
  return Status::IOError(std::string(op) + ": " + ErrorText(err));
}

}  // namespace

void Init() {
  static std::once_flag once;
  std::call_once(once, [] {
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
  });
}

Socket::Socket(Socket&& other) noexcept : fd_(other.fd_) { other.fd_ = kInvalid; }

Socket& Socket::operator=(Socket&& other) noexcept {
  if (this != &other) {
    Close();
    fd_ = other.fd_;
    other.fd_ = kInvalid;
  }
  return *this;
}

bool Socket::valid() const { return fd_ != kInvalid; }

void Socket::Close() {
  if (valid()) {
    CloseNative(fd_);
    fd_ = kInvalid;
  }
}

void Socket::Shutdown() const {
  if (!valid()) return;
#ifdef _WIN32
  shutdown(static_cast<SOCKET>(fd_), SD_BOTH);
#else
  ::shutdown(fd_, SHUT_RDWR);
#endif
}

void Socket::SetNoDelay() const {
  int one = 1;
  setsockopt(static_cast<decltype(socket(0, 0, 0))>(fd_), IPPROTO_TCP, TCP_NODELAY,
             reinterpret_cast<const char*>(&one), sizeof(one));
}

Status Socket::Listen(const std::string& host, std::uint16_t port, Socket* out) {
  Init();
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  addrinfo* res = nullptr;
  const std::string service = std::to_string(port);
  if (const int rc =
          getaddrinfo(host.empty() ? nullptr : host.c_str(), service.c_str(), &hints, &res);
      rc != 0) {
    return Status::InvalidArgument("dirección inválida: " + host);
  }
  Status last = Status::IOError("no se pudo escuchar en " + host);
  for (addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
    const auto fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    Socket s(static_cast<NativeSocket>(fd));
    if (!s.valid()) {
      last = NetError("socket");
      continue;
    }
    int one = 1;
#ifdef _WIN32
    // En Windows SO_REUSEADDR permite robar un puerto ocupado; se usa el
    // modo exclusivo en su lugar.
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&one),
               sizeof(one));
#else
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
    if (bind(fd, ai->ai_addr, static_cast<socklen_t>(ai->ai_addrlen)) != 0) {
      last = NetError("bind");
      continue;
    }
    if (listen(fd, 128) != 0) {
      last = NetError("listen");
      continue;
    }
    freeaddrinfo(res);
    *out = std::move(s);
    return Status::Ok();
  }
  freeaddrinfo(res);
  return last;
}

Status Socket::Connect(const std::string& host, std::uint16_t port, Socket* out) {
  Init();
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  const std::string service = std::to_string(port);
  if (getaddrinfo(host.c_str(), service.c_str(), &hints, &res) != 0) {
    return Status::InvalidArgument("no se pudo resolver " + host);
  }
  Status last = Status::IOError("no se pudo conectar a " + host);
  for (addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
    const auto fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    Socket s(static_cast<NativeSocket>(fd));
    if (!s.valid()) continue;
    if (connect(fd, ai->ai_addr, static_cast<socklen_t>(ai->ai_addrlen)) != 0) {
      last = NetError("connect");
      continue;
    }
    s.SetNoDelay();
    freeaddrinfo(res);
    *out = std::move(s);
    return Status::Ok();
  }
  freeaddrinfo(res);
  return last;
}

Status Socket::Accept(Socket* client) const {
  sockaddr_storage addr{};
  socklen_t len = sizeof(addr);
  while (true) {
    const auto fd = accept(static_cast<decltype(socket(0, 0, 0))>(fd_),
                           reinterpret_cast<sockaddr*>(&addr), &len);
    Socket s(static_cast<NativeSocket>(fd));
    if (s.valid()) {
      s.SetNoDelay();
      *client = std::move(s);
      return Status::Ok();
    }
#ifndef _WIN32
    if (errno == EINTR) continue;
#endif
    return NetError("accept");
  }
}

bool Socket::WaitReadable(int timeout_ms) const {
#ifdef _WIN32
  WSAPOLLFD p{};
  p.fd = static_cast<SOCKET>(fd_);
  p.events = POLLRDNORM;
  return WSAPoll(&p, 1, timeout_ms) > 0;
#else
  pollfd p{};
  p.fd = fd_;
  p.events = POLLIN;
  return ::poll(&p, 1, timeout_ms) > 0;
#endif
}

Status Socket::Recv(char* buf, std::size_t n, std::size_t* got) const {
  while (true) {
#ifdef _WIN32
    const int r = recv(static_cast<SOCKET>(fd_), buf, static_cast<int>(n), 0);
#else
    const ssize_t r = ::recv(fd_, buf, n, 0);
#endif
    if (r >= 0) {
      *got = static_cast<std::size_t>(r);
      return Status::Ok();
    }
#ifndef _WIN32
    if (errno == EINTR) continue;
#endif
    return NetError("recv");
  }
}

Status Socket::SendAll(std::string_view data) const {
  while (!data.empty()) {
#ifdef _WIN32
    const int w = send(static_cast<SOCKET>(fd_), data.data(), static_cast<int>(data.size()), 0);
#else
    const ssize_t w = ::send(fd_, data.data(), data.size(), 0);
#endif
    if (w < 0) {
#ifndef _WIN32
      if (errno == EINTR) continue;
#endif
      return NetError("send");
    }
    data.remove_prefix(static_cast<std::size_t>(w));
  }
  return Status::Ok();
}

std::uint16_t Socket::LocalPort() const {
  sockaddr_storage addr{};
  socklen_t len = sizeof(addr);
  if (getsockname(static_cast<decltype(socket(0, 0, 0))>(fd_), reinterpret_cast<sockaddr*>(&addr),
                  &len) != 0) {
    return 0;
  }
  if (addr.ss_family == AF_INET) return ntohs(reinterpret_cast<sockaddr_in*>(&addr)->sin_port);
  if (addr.ss_family == AF_INET6) return ntohs(reinterpret_cast<sockaddr_in6*>(&addr)->sin6_port);
  return 0;
}

std::string Socket::PeerAddress() const {
  sockaddr_storage addr{};
  socklen_t len = sizeof(addr);
  if (getpeername(static_cast<decltype(socket(0, 0, 0))>(fd_), reinterpret_cast<sockaddr*>(&addr),
                  &len) != 0) {
    return "?";
  }
  char host[NI_MAXHOST] = {};
  char serv[NI_MAXSERV] = {};
  if (getnameinfo(reinterpret_cast<sockaddr*>(&addr), len, host, sizeof(host), serv, sizeof(serv),
                  NI_NUMERICHOST | NI_NUMERICSERV) != 0) {
    return "?";
  }
  return std::string(host) + ":" + serv;
}

}  // namespace stratakv::net
