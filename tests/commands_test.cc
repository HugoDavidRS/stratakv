#include "server/commands.h"

#include <gtest/gtest.h>

#include "db_fixture.h"

namespace stratakv::server {
namespace {

class CommandsTest : public test::DbFixture {
 protected:
  void SetUp() override {
    Open();
    handler_ = std::make_unique<CommandHandler>(db_.get(), &counters_, false);
  }

  std::string Run(resp::Command cmd) {
    bool close = false;
    return handler_->Execute(cmd, &close);
  }

  ServerCounters counters_;
  std::unique_ptr<CommandHandler> handler_;
};

TEST_F(CommandsTest, PingEchoYComandoDesconocido) {
  EXPECT_EQ(Run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(Run({"ping", "hola"}), "$4\r\nhola\r\n");
  EXPECT_EQ(Run({"ECHO", "x"}), "$1\r\nx\r\n");
  EXPECT_EQ(Run({"FLUSHALL"}).substr(0, 4), "-ERR");
}

TEST_F(CommandsTest, SetGetDel) {
  EXPECT_EQ(Run({"SET", "k", "v"}), "+OK\r\n");
  EXPECT_EQ(Run({"get", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(Run({"GET", "nada"}), "$-1\r\n");
  EXPECT_EQ(Run({"DEL", "k", "nada"}), ":1\r\n");
  EXPECT_EQ(Run({"GET", "k"}), "$-1\r\n");
}

TEST_F(CommandsTest, SetConOpcionesSeRechazaConMensajeClaro) {
  EXPECT_NE(Run({"SET", "k", "v", "EX", "10"}).find("no admite opciones"), std::string::npos);
  EXPECT_NE(Run({"SET", "k"}).find("número de argumentos"), std::string::npos);
}

TEST_F(CommandsTest, MsetMgetExists) {
  EXPECT_EQ(Run({"MSET", "a", "1", "b", "2"}), "+OK\r\n");
  EXPECT_EQ(Run({"MGET", "a", "x", "b"}), "*3\r\n$1\r\n1\r\n$-1\r\n$1\r\n2\r\n");
  EXPECT_EQ(Run({"EXISTS", "a", "b", "x"}), ":2\r\n");
  EXPECT_EQ(Run({"MSET", "a"}).substr(0, 4), "-ERR");
}

TEST_F(CommandsTest, RangeConLimitesYCotas) {
  for (const char* k : {"a", "b", "c", "d", "e"}) Run({"SET", k, std::string(k) + "!"});
  EXPECT_EQ(Run({"RANGE", "b", "d"}), resp::Array({"b", "b!", "c", "c!"}));
  EXPECT_EQ(Run({"RANGE", "-", "+", "LIMIT", "2"}), resp::Array({"a", "a!", "b", "b!"}));
  EXPECT_EQ(Run({"RANGE", "d", "+"}), resp::Array({"d", "d!", "e", "e!"}));
  EXPECT_EQ(Run({"RANGE", "x", "+"}), "*0\r\n");
  EXPECT_EQ(Run({"RANGE", "a", "+", "LIMIT", "0"}).substr(0, 4), "-ERR");
  EXPECT_EQ(Run({"RANGE", "a", "+", "TOPE", "2"}).substr(0, 4), "-ERR");
}

TEST_F(CommandsTest, InfoTraeSeccionesYContadores) {
  Run({"SET", "k", "v"});
  const std::string info = Run({"INFO"});
  EXPECT_NE(info.find("# Server"), std::string::npos);
  EXPECT_NE(info.find("writes:1"), std::string::npos);
  EXPECT_NE(info.find("L0:files="), std::string::npos);
  EXPECT_NE(info.find("write_amplification:"), std::string::npos);
}

TEST_F(CommandsTest, FlushYQuit) {
  Run({"SET", "k", "v"});
  EXPECT_EQ(Run({"STRATA.FLUSH"}), "+OK\r\n");
  EXPECT_GE(db_->GetStats().flushes, 1u);
  bool close = false;
  EXPECT_EQ(handler_->Execute({"QUIT"}, &close), "+OK\r\n");
  EXPECT_TRUE(close);
}

}  // namespace
}  // namespace stratakv::server
