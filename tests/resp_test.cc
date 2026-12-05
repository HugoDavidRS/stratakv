#include "server/resp.h"

#include <gtest/gtest.h>

namespace stratakv::resp {
namespace {

TEST(RespParser, ArregloDeBulks) {
  Parser p;
  p.Feed("*3\r\n$3\r\nSET\r\n$5\r\nclave\r\n$5\r\nvalor\r\n");
  auto cmd = p.Next();
  ASSERT_TRUE(cmd.has_value());
  EXPECT_EQ(*cmd, (Command{"SET", "clave", "valor"}));
  EXPECT_FALSE(p.Next().has_value());
  EXPECT_EQ(p.buffered(), 0u);
}

TEST(RespParser, ComandoPartidoEnCualquierByte) {
  const std::string wire = "*2\r\n$3\r\nGET\r\n$10\r\nuna\r\nclave\r\n";
  for (std::size_t cut = 0; cut <= wire.size(); ++cut) {
    Parser p;
    p.Feed(wire.substr(0, cut));
    auto first = p.Next();
    p.Feed(wire.substr(cut));
    auto cmd = first ? first : p.Next();
    ASSERT_TRUE(cmd.has_value()) << "corte en " << cut;
    EXPECT_EQ((*cmd)[1], "una\r\nclave") << "los bulks pueden contener \\r\\n";
  }
}

TEST(RespParser, VariosComandosSeguidosPipelining) {
  Parser p;
  p.Feed("*1\r\n$4\r\nPING\r\n*2\r\n$4\r\nECHO\r\n$2\r\nhi\r\nPING\r\n");
  EXPECT_EQ(p.Next()->front(), "PING");
  EXPECT_EQ(p.Next()->at(1), "hi");
  EXPECT_EQ(p.Next()->front(), "PING");
  EXPECT_FALSE(p.Next().has_value());
}

TEST(RespParser, ComandosEnLineaConComillas) {
  Parser p;
  p.Feed("SET saludo \"hola mundo\\n\"\r\n\r\n  GET   saludo  \r\n");
  EXPECT_EQ(*p.Next(), (Command{"SET", "saludo", "hola mundo\n"}));
  EXPECT_EQ(*p.Next(), (Command{"GET", "saludo"}));
}

TEST(RespParser, ArgumentoBinarioYVacio) {
  Parser p;
  const std::string bin("\0\xff", 2);
  p.Feed(EncodeCommand({"SET", bin, ""}));
  EXPECT_EQ(*p.Next(), (Command{"SET", bin, ""}));
}

TEST(RespParser, ErroresDeProtocolo) {
  for (const char* bad :
       {"*x\r\n", "*1\r\n:3\r\n", "*1\r\n$-5\r\n", "*1\r\n$3\r\nabcXY", "SET \"sin cerrar\r\n"}) {
    Parser p;
    p.Feed(bad);
    EXPECT_FALSE(p.Next().has_value()) << bad;
    EXPECT_FALSE(p.error().empty()) << bad;
  }
}

TEST(RespParser, LimitesProtegenLaMemoria) {
  Parser p(Parser::Limits{.max_bulk_bytes = 10, .max_args = 3, .max_inline_bytes = 16});
  p.Feed("*1\r\n$11\r\n");
  EXPECT_FALSE(p.Next().has_value());
  EXPECT_FALSE(p.error().empty());

  Parser q(Parser::Limits{.max_bulk_bytes = 10, .max_args = 3, .max_inline_bytes = 16});
  q.Feed("*4\r\n");
  EXPECT_FALSE(q.Next().has_value());
  EXPECT_FALSE(q.error().empty());

  Parser r(Parser::Limits{.max_bulk_bytes = 10, .max_args = 3, .max_inline_bytes = 16});
  r.Feed(std::string(100, 'a'));  // línea sin fin
  EXPECT_FALSE(r.Next().has_value());
  EXPECT_FALSE(r.error().empty());
}

TEST(RespReply, CodificarYDecodificar) {
  const std::string wire = SimpleString("OK") + Error("ERR x") + Integer(-42) + Bulk("hola") +
                           NullBulk() + Array({"a", "b"});
  std::string_view in(wire);
  Reply r;
  auto take = [&] {
    const long long used = ParseReply(in, &r);
    EXPECT_GT(used, 0);
    in.remove_prefix(static_cast<std::size_t>(used));
  };
  take();
  EXPECT_EQ(r.type, Reply::Type::kSimple);
  EXPECT_EQ(r.str, "OK");
  take();
  EXPECT_EQ(r.type, Reply::Type::kError);
  take();
  EXPECT_EQ(r.integer, -42);
  take();
  EXPECT_EQ(r.str, "hola");
  take();
  EXPECT_EQ(r.type, Reply::Type::kNil);
  take();
  ASSERT_EQ(r.elements.size(), 2u);
  EXPECT_EQ(r.elements[1].str, "b");
  EXPECT_TRUE(in.empty());

  EXPECT_EQ(ParseReply("$5\r\nho", &r), 0) << "incompleta";
  EXPECT_EQ(ParseReply("?raro\r\n", &r), -1);
}

}  // namespace
}  // namespace stratakv::resp
