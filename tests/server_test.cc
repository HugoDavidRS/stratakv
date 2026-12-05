// Pruebas de punta a punta: servidor real en un puerto libre y clientes por TCP.

#include "server/server.h"

#include <gtest/gtest.h>

#include <thread>

#include "db_fixture.h"

namespace stratakv::server {
namespace {

class TestClient {
 public:
  explicit TestClient(std::uint16_t port) {
    const Status s = net::Socket::Connect("127.0.0.1", port, &socket_);
    EXPECT_TRUE(s.ok()) << s.ToString();
  }

  Status SendRaw(std::string_view raw) { return socket_.SendAll(raw); }

  resp::Reply Read() {
    resp::Reply r;
    char buf[4096];
    while (true) {
      const long long used = resp::ParseReply(pending_, &r);
      if (used > 0) {
        pending_.erase(0, static_cast<std::size_t>(used));
        return r;
      }
      if (used < 0) {
        ADD_FAILURE() << "respuesta inválida";
        return r;
      }
      std::size_t got = 0;
      if (!socket_.Recv(buf, sizeof(buf), &got).ok() || got == 0) {
        closed_ = true;
        return r;
      }
      pending_.append(buf, got);
    }
  }

  resp::Reply Call(const resp::Command& cmd) {
    EXPECT_TRUE(SendRaw(resp::EncodeCommand(cmd)).ok());
    return Read();
  }

  [[nodiscard]] bool closed() const { return closed_; }

 private:
  net::Socket socket_;
  std::string pending_;
  bool closed_ = false;
};

class ServerTest : public test::DbFixture {
 protected:
  void StartServer(std::size_t max_connections = 64) {
    Open();
    ServerOptions o;
    o.port = 0;  // puerto libre
    o.max_connections = max_connections;
    server_ = std::make_unique<Server>(db_.get(), o);
    ASSERT_TRUE(server_->Start().ok());
    ASSERT_NE(server_->port(), 0);
  }

  void TearDown() override { server_.reset(); }

  std::unique_ptr<Server> server_;
};

TEST_F(ServerTest, SetYGetPorTcp) {
  StartServer();
  TestClient c(server_->port());
  EXPECT_EQ(c.Call({"SET", "saludo", "hola"}).str, "OK");
  EXPECT_EQ(c.Call({"GET", "saludo"}).str, "hola");
  EXPECT_EQ(c.Call({"GET", "nada"}).type, resp::Reply::Type::kNil);
}

TEST_F(ServerTest, PipeliningRespondeEnOrden) {
  StartServer();
  TestClient c(server_->port());
  std::string batch;
  for (int i = 0; i < 200; ++i)
    batch += resp::EncodeCommand({"SET", "k" + std::to_string(i), std::to_string(i)});
  for (int i = 0; i < 200; ++i) batch += resp::EncodeCommand({"GET", "k" + std::to_string(i)});
  ASSERT_TRUE(c.SendRaw(batch).ok());
  for (int i = 0; i < 200; ++i) EXPECT_EQ(c.Read().str, "OK");
  for (int i = 0; i < 200; ++i) EXPECT_EQ(c.Read().str, std::to_string(i));
}

TEST_F(ServerTest, ComandosEnLineaComoTelnet) {
  StartServer();
  TestClient c(server_->port());
  ASSERT_TRUE(c.SendRaw("SET x \"con espacios\"\r\nGET x\r\n").ok());
  EXPECT_EQ(c.Read().str, "OK");
  EXPECT_EQ(c.Read().str, "con espacios");
}

TEST_F(ServerTest, ErrorDeProtocoloCierraLaConexion) {
  StartServer();
  TestClient c(server_->port());
  ASSERT_TRUE(c.SendRaw("*1\r\n:boom\r\n").ok());
  const auto r = c.Read();
  EXPECT_EQ(r.type, resp::Reply::Type::kError);
  c.Read();
  EXPECT_TRUE(c.closed());
}

TEST_F(ServerTest, QuitCierraLaConexion) {
  StartServer();
  TestClient c(server_->port());
  EXPECT_EQ(c.Call({"QUIT"}).str, "OK");
  c.Read();
  EXPECT_TRUE(c.closed());
}

TEST_F(ServerTest, VariosClientesConcurrentes) {
  StartServer();
  constexpr int kClients = 8;
  constexpr int kOps = 300;
  std::vector<std::thread> threads;
  std::atomic<int> errors{0};
  for (int t = 0; t < kClients; ++t) {
    threads.emplace_back([&, t] {
      TestClient c(server_->port());
      for (int i = 0; i < kOps; ++i) {
        const std::string k = "c" + std::to_string(t) + "-" + std::to_string(i);
        if (c.Call({"SET", k, k}).str != "OK") ++errors;
        if (c.Call({"GET", k}).str != k) ++errors;
      }
    });
  }
  for (auto& th : threads) th.join();
  EXPECT_EQ(errors.load(), 0);
  EXPECT_EQ(server_->counters().connections_total.load(), static_cast<std::uint64_t>(kClients));
}

TEST_F(ServerTest, RechazaConexionesPorEncimaDelMaximo) {
  StartServer(1);
  TestClient first(server_->port());
  EXPECT_EQ(first.Call({"PING"}).str, "PONG");
  TestClient second(server_->port());
  const auto r = second.Read();
  EXPECT_EQ(r.type, resp::Reply::Type::kError);
  EXPECT_NE(r.str.find("demasiadas conexiones"), std::string::npos);
}

TEST_F(ServerTest, StopCierraClientesQueEsperan) {
  StartServer();
  TestClient c(server_->port());
  EXPECT_EQ(c.Call({"PING"}).str, "PONG");
  server_->Stop();  // no debe quedarse colgado con un cliente conectado
  c.Read();
  EXPECT_TRUE(c.closed());
}

}  // namespace
}  // namespace stratakv::server
