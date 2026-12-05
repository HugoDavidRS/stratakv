#include "util/coding.h"

#include <gtest/gtest.h>

#include <limits>
#include <vector>

namespace stratakv {
namespace {

TEST(Coding, Fixed32Y64SonLittleEndian) {
  std::string s;
  PutFixed32(&s, 0x04030201U);
  PutFixed64(&s, 0x0807060504030201ULL);
  ASSERT_EQ(s.size(), 12u);
  EXPECT_EQ(s[0], 1);
  EXPECT_EQ(s[3], 4);
  EXPECT_EQ(s[4], 1);
  EXPECT_EQ(s[11], 8);
  EXPECT_EQ(DecodeFixed32(s.data()), 0x04030201U);
  EXPECT_EQ(DecodeFixed64(s.data() + 4), 0x0807060504030201ULL);
}

TEST(Coding, Varint64IdaYVuelta) {
  std::vector<std::uint64_t> values = {0, 1, 127, 128, 255, 300, 16383, 16384};
  for (int shift = 0; shift < 64; ++shift) {
    const std::uint64_t power = std::uint64_t{1} << shift;
    values.push_back(power);
    values.push_back(power - 1);
    values.push_back(power + 1);
  }
  values.push_back(std::numeric_limits<std::uint64_t>::max());

  std::string s;
  for (const auto v : values) PutVarint64(&s, v);
  std::string_view in(s);
  for (const auto expected : values) {
    std::uint64_t actual = 0;
    ASSERT_TRUE(GetVarint64(&in, &actual));
    EXPECT_EQ(actual, expected);
  }
  EXPECT_TRUE(in.empty());
}

TEST(Coding, VarintLengthCoincideConLoEscrito) {
  for (const std::uint64_t v : {0ULL, 127ULL, 128ULL, 1ULL << 35, ~0ULL}) {
    std::string s;
    PutVarint64(&s, v);
    EXPECT_EQ(static_cast<int>(s.size()), VarintLength(v));
  }
  EXPECT_EQ(VarintLength(~0ULL), 10);
}

TEST(Coding, VarintTruncadoFalla) {
  std::string s;
  PutVarint32(&s, 1u << 30);
  for (std::size_t cut = 0; cut < s.size(); ++cut) {
    std::string_view in(s.data(), cut);
    std::uint32_t v = 0;
    EXPECT_FALSE(GetVarint32(&in, &v)) << "corte en " << cut;
  }
}

TEST(Coding, Varint32RechazaValoresDe64Bits) {
  std::string s;
  PutVarint64(&s, std::uint64_t{1} << 40);
  std::string_view in(s);
  std::uint32_t v = 0;
  EXPECT_FALSE(GetVarint32(&in, &v));
}

TEST(Coding, VarintDemasiadoLargoFalla) {
  const std::string s(11, static_cast<char>(0x80));  // nunca termina
  std::string_view in(s);
  std::uint64_t v = 0;
  EXPECT_FALSE(GetVarint64(&in, &v));
}

TEST(Coding, LengthPrefixed) {
  std::string s;
  PutLengthPrefixed(&s, "");
  PutLengthPrefixed(&s, "hola");
  PutLengthPrefixed(&s, std::string(300, 'x'));
  std::string_view in(s);
  std::string_view out;
  ASSERT_TRUE(GetLengthPrefixed(&in, &out));
  EXPECT_EQ(out, "");
  ASSERT_TRUE(GetLengthPrefixed(&in, &out));
  EXPECT_EQ(out, "hola");
  ASSERT_TRUE(GetLengthPrefixed(&in, &out));
  EXPECT_EQ(out, std::string(300, 'x'));
  EXPECT_TRUE(in.empty());
}

TEST(Coding, LengthPrefixedConLargoMentirosoFalla) {
  std::string s;
  PutVarint32(&s, 10);
  s += "abc";
  std::string_view in(s);
  std::string_view out;
  EXPECT_FALSE(GetLengthPrefixed(&in, &out));
  EXPECT_EQ(in.size(), s.size()) << "no debe consumir nada si falla";
}

}  // namespace
}  // namespace stratakv
