#include <gtest/gtest.h>

#include "db/version.h"

namespace stratakv {
namespace {

FilePtr File(std::uint64_t number, std::string smallest, std::string largest) {
  auto f = std::make_shared<FileMetaData>();
  f->number = number;
  f->size = number * 1000;
  f->entries = number * 10;
  f->smallest = std::move(smallest);
  f->largest = std::move(largest);
  return f;
}

TEST(Manifest, IdaYVuelta) {
  Manifest m;
  m.next_file_number = 42;
  m.last_sequence = 123456789;
  m.log_number = 40;
  m.compact_pointer[1] = "m";
  m.files[0] = {File(39, "a", "z"), File(38, "b", "y")};
  m.files[1] = {File(10, "a", "f"), File(11, "g", "p")};
  m.files[3] = {File(5, std::string("\0bin", 4), "zz")};

  Manifest out;
  ASSERT_TRUE(Manifest::Decode(m.Encode(), &out).ok());
  EXPECT_EQ(out.next_file_number, 42u);
  EXPECT_EQ(out.last_sequence, 123456789u);
  EXPECT_EQ(out.log_number, 40u);
  EXPECT_EQ(out.compact_pointer[1], "m");
  ASSERT_EQ(out.files[0].size(), 2u);
  EXPECT_EQ(out.files[0][1]->number, 38u);
  EXPECT_EQ(out.files[1][1]->smallest, "g");
  EXPECT_EQ(out.files[1][1]->size, 11000u);
  ASSERT_EQ(out.files[3].size(), 1u);
  EXPECT_EQ(out.files[3][0]->smallest, std::string("\0bin", 4));
  EXPECT_TRUE(out.files[2].empty());
}

TEST(Manifest, CualquierByteCambiadoSeDetecta) {
  Manifest m;
  m.files[1] = {File(3, "a", "b")};
  const std::string good = m.Encode();
  for (std::size_t i = 0; i < good.size(); ++i) {
    std::string bad = good;
    bad[i] = static_cast<char>(bad[i] ^ 0x01);
    Manifest out;
    EXPECT_TRUE(Manifest::Decode(bad, &out).IsCorruption()) << "byte " << i;
  }
  Manifest out;
  EXPECT_TRUE(Manifest::Decode(good.substr(0, good.size() - 1), &out).IsCorruption());
}

TEST(Version, OverlappingYBytesPorNivel) {
  Version v;
  v.files[1] = {File(1, "a", "c"), File(2, "d", "f"), File(3, "g", "k")};
  EXPECT_EQ(v.Overlapping(1, "b", "e").size(), 2u);
  EXPECT_EQ(v.Overlapping(1, "l", "z").size(), 0u);
  EXPECT_EQ(v.Overlapping(1, "f", "g").size(), 2u) << "los extremos cuentan";
  EXPECT_EQ(v.LevelBytes(1), 6000u);
  EXPECT_EQ(v.LevelBytes(2), 0u);
}

TEST(FileMetaData, LaAccionDeObsoletoCorreAlSoltarLaUltimaReferencia) {
  bool ran = false;
  auto f = File(1, "a", "b");
  auto copy = f;
  f->on_obsolete = [&ran] { ran = true; };
  f.reset();
  EXPECT_FALSE(ran);
  copy.reset();
  EXPECT_TRUE(ran);
}

}  // namespace
}  // namespace stratakv
