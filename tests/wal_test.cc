#include <gtest/gtest.h>

#include <fstream>

#include "test_util.h"
#include "wal/log_format.h"
#include "wal/log_reader.h"
#include "wal/log_writer.h"

namespace stratakv {
namespace {

class WalTest : public ::testing::Test {
 protected:
  void Write(const std::vector<std::string>& records) {
    std::unique_ptr<WritableFile> file;
    ASSERT_TRUE(WritableFile::Create(path_, &file).ok());
    wal::Writer writer(std::move(file));
    for (const auto& r : records) ASSERT_TRUE(writer.AddRecord(r, false).ok());
    ASSERT_TRUE(writer.Close().ok());
  }

  std::vector<std::string> ReadAll(std::uint64_t* dropped = nullptr) {
    std::unique_ptr<RandomAccessFile> file;
    EXPECT_TRUE(RandomAccessFile::Open(path_, &file).ok());
    wal::Reader reader(std::move(file));
    std::vector<std::string> out;
    std::string record;
    while (reader.ReadRecord(&record)) out.push_back(record);
    EXPECT_TRUE(reader.status().ok());
    if (dropped != nullptr) *dropped = reader.dropped_bytes();
    return out;
  }

  void Truncate(std::uint64_t size) { std::filesystem::resize_file(path_, size); }

  void FlipByte(std::uint64_t offset) {
    std::fstream f(path_, std::ios::in | std::ios::out | std::ios::binary);
    f.seekg(static_cast<std::streamoff>(offset));
    char c = 0;
    f.get(c);
    f.seekp(static_cast<std::streamoff>(offset));
    f.put(static_cast<char>(c ^ 0x40));
  }

  test::TempDir dir_;
  std::filesystem::path path_ = dir_.path() / "000001.log";
};

TEST_F(WalTest, IdaYVuelta) {
  const std::vector<std::string> records = {"uno", "", std::string(100000, 'x'), "último"};
  Write(records);
  std::uint64_t dropped = 99;
  EXPECT_EQ(ReadAll(&dropped), records);
  EXPECT_EQ(dropped, 0u);
}

TEST_F(WalTest, ArchivoVacio) {
  Write({});
  EXPECT_TRUE(ReadAll().empty());
}

// Simula que el proceso murió a mitad de escribir el último registro: en
// cualquier punto de corte se recuperan intactos todos los anteriores.
TEST_F(WalTest, ColaCortadaEnCualquierPuntoSeDescarta) {
  Write({"primero", "segundo", "tercero-mas-largo"});
  const auto full = std::filesystem::file_size(path_);
  const std::uint64_t last_start = full - (wal::kHeaderSize + 17);
  for (std::uint64_t cut = last_start + 1; cut < full; ++cut) {
    Write({"primero", "segundo", "tercero-mas-largo"});
    Truncate(cut);
    std::uint64_t dropped = 0;
    const auto got = ReadAll(&dropped);
    ASSERT_EQ(got.size(), 2u) << "corte en " << cut;
    EXPECT_EQ(got[1], "segundo");
    EXPECT_EQ(dropped, cut - last_start);
  }
}

TEST_F(WalTest, ByteDanadoDetieneLaLectura) {
  Write({"aaaa", "bbbb", "cccc"});
  FlipByte(wal::kHeaderSize + 4 + wal::kHeaderSize + 1);  // dentro de "bbbb"
  std::uint64_t dropped = 0;
  const auto got = ReadAll(&dropped);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0], "aaaa");
  EXPECT_GT(dropped, 0u);
}

TEST_F(WalTest, LargoCorruptoNoReservaMemoriaAbsurda) {
  Write({"datos"});
  FlipByte(7);  // byte alto del largo
  std::uint64_t dropped = 0;
  EXPECT_TRUE(ReadAll(&dropped).empty());
  EXPECT_EQ(dropped, std::filesystem::file_size(path_));
}

}  // namespace
}  // namespace stratakv
