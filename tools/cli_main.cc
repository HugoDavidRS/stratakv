// stratakv-cli: cliente interactivo mínimo (también sirve redis-cli).
//
//   stratakv-cli                      modo interactivo
//   stratakv-cli SET saludo hola      un solo comando

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

#include "server/resp.h"
#include "server/socket.h"

namespace {

using stratakv::resp::Reply;

void Print(const Reply& r, const std::string& indent = "") {
  switch (r.type) {
    case Reply::Type::kSimple:
      std::cout << r.str << "\n";
      break;
    case Reply::Type::kError:
      std::cout << "(error) " << r.str << "\n";
      break;
    case Reply::Type::kInteger:
      std::cout << "(integer) " << r.integer << "\n";
      break;
    case Reply::Type::kNil:
      std::cout << "(nil)\n";
      break;
    case Reply::Type::kBulk:
      std::cout << '"' << r.str << "\"\n";
      break;
    case Reply::Type::kArray:
      if (r.elements.empty()) {
        std::cout << "(empty array)\n";
        break;
      }
      for (std::size_t i = 0; i < r.elements.size(); ++i) {
        if (i > 0) std::cout << indent;
        const std::string n = std::to_string(i + 1) + ") ";
        std::cout << n;
        Print(r.elements[i], indent + std::string(n.size(), ' '));
      }
      break;
  }
}

// INFO devuelve texto con \r\n: se muestra tal cual en vez de entre comillas.
void PrintTopLevel(const stratakv::resp::Command& cmd, const Reply& r) {
  if (r.type == Reply::Type::kBulk && !cmd.empty() && (cmd[0] == "INFO" || cmd[0] == "info")) {
    std::string text = r.str;
    std::string::size_type p = 0;
    while ((p = text.find('\r', p)) != std::string::npos) text.erase(p, 1);
    std::cout << text;
    return;
  }
  Print(r);
}

// Separa una línea en argumentos respetando comillas dobles.
bool Split(const std::string& line, stratakv::resp::Command* out) {
  stratakv::resp::Parser parser;
  parser.Feed(line + "\r\n");
  auto cmd = parser.Next();
  if (!parser.error().empty()) {
    std::cout << "(error) " << parser.error() << "\n";
    return false;
  }
  if (!cmd) return false;
  *out = std::move(*cmd);
  return true;
}

class Client {
 public:
  stratakv::Status Connect(const std::string& host, std::uint16_t port) {
    return stratakv::net::Socket::Connect(host, port, &socket_);
  }

  stratakv::Status Call(const stratakv::resp::Command& cmd, Reply* reply) {
    if (auto s = socket_.SendAll(stratakv::resp::EncodeCommand(cmd)); !s.ok()) return s;
    char buf[16 * 1024];
    while (true) {
      const long long used = stratakv::resp::ParseReply(pending_, reply);
      if (used < 0) return stratakv::Status::Corruption("respuesta RESP inválida");
      if (used > 0) {
        pending_.erase(0, static_cast<std::size_t>(used));
        return stratakv::Status::Ok();
      }
      std::size_t got = 0;
      if (auto s = socket_.Recv(buf, sizeof(buf), &got); !s.ok()) return s;
      if (got == 0) return stratakv::Status::IOError("el servidor cerró la conexión");
      pending_.append(buf, got);
    }
  }

 private:
  stratakv::net::Socket socket_;
  std::string pending_;
};

}  // namespace

int main(int argc, char** argv) {
  std::string host = "127.0.0.1";
  std::uint16_t port = 6380;
  stratakv::resp::Command oneshot;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (oneshot.empty() && (arg == "-h" || arg == "--host") && i + 1 < argc) {
      host = argv[++i];
    } else if (oneshot.empty() && (arg == "-p" || arg == "--port") && i + 1 < argc) {
      port = static_cast<std::uint16_t>(std::strtoul(argv[++i], nullptr, 10));
    } else {
      oneshot.push_back(arg);
    }
  }

  Client client;
  if (auto s = client.Connect(host, port); !s.ok()) {
    std::cerr << "No se pudo conectar a " << host << ":" << port << ": " << s.ToString() << "\n";
    return 1;
  }

  if (!oneshot.empty()) {
    Reply r;
    if (auto s = client.Call(oneshot, &r); !s.ok()) {
      std::cerr << s.ToString() << "\n";
      return 1;
    }
    PrintTopLevel(oneshot, r);
    return r.type == Reply::Type::kError ? 1 : 0;
  }

  const std::string prompt = host + ":" + std::to_string(port) + "> ";
  std::string line;
  while (true) {
    std::cout << prompt << std::flush;
    if (!std::getline(std::cin, line)) break;
    stratakv::resp::Command cmd;
    if (!Split(line, &cmd)) continue;
    if (cmd[0] == "exit" || cmd[0] == "salir") break;
    Reply r;
    if (auto s = client.Call(cmd, &r); !s.ok()) {
      std::cerr << s.ToString() << "\n";
      return 1;
    }
    PrintTopLevel(cmd, r);
    if (cmd[0] == "QUIT" || cmd[0] == "quit") break;
  }
  return 0;
}
