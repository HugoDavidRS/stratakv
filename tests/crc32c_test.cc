#include "util/crc32c.h"

#include <gtest/gtest.h>

#include <string>

namespace stratakv::crc32c {
namespace {

// Vectores del RFC 3720, apéndice B.4.
TEST(Crc32c, VectoresDelRfc3720) {
  const std::string zeros(32, '\0');
  EXPECT_EQ(Value(zeros), 0x8a9136aaU);

  const std::string ones(32, static_cast<char>(0xff));
  EXPECT_EQ(Value(ones), 0x62a8ab43U);

  std::string ascending(32, '\0');
  for (int i = 0; i < 32; ++i) ascending[static_cast<std::size_t>(i)] = static_cast<char>(i);
  EXPECT_EQ(Value(ascending), 0x46dd794eU);

  std::string descending(32, '\0');
  for (int i = 0; i < 32; ++i) descending[static_cast<std::size_t>(i)] = static_cast<char>(31 - i);
  EXPECT_EQ(Value(descending), 0x113fdb5cU);
}

TEST(Crc32c, CadenaConocida) { EXPECT_EQ(Value("123456789"), 0xe3069283U); }

TEST(Crc32c, ExtendEquivaleACalcularTodoJunto) {
  const std::string a = "hola ";
  const std::string b = "mundo, con varios bytes para pasar del bloque de 4";
  EXPECT_EQ(Extend(Value(a), b.data(), b.size()), Value(a + b));
}

TEST(Crc32c, MascaraEsReversibleYCambiaElValor) {
  const std::uint32_t crc = Value("foo");
  EXPECT_NE(Mask(crc), crc);
  EXPECT_NE(Mask(Mask(crc)), crc);
  EXPECT_EQ(Unmask(Mask(crc)), crc);
  EXPECT_EQ(Unmask(Unmask(Mask(Mask(crc)))), crc);
}

}  // namespace
}  // namespace stratakv::crc32c
