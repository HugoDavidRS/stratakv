#include "stratakv/write_batch.h"

#include <gtest/gtest.h>

#include "db/write_batch_internal.h"

namespace stratakv {
namespace {

class Recorder final : public WriteBatch::Handler {
 public:
  void Put(std::string_view key, std::string_view value) override {
    log += "Put(" + std::string(key) + "," + std::string(value) + ")";
  }
  void Delete(std::string_view key) override { log += "Delete(" + std::string(key) + ")"; }
  std::string log;
};

TEST(WriteBatch, VacioNoTieneOperaciones) {
  WriteBatch b;
  EXPECT_EQ(b.Count(), 0u);
  Recorder r;
  ASSERT_TRUE(b.Iterate(r).ok());
  EXPECT_EQ(r.log, "");
}

TEST(WriteBatch, ConservaElOrden) {
  WriteBatch b;
  b.Put("a", "1");
  b.Delete("b");
  b.Put("c", "");
  EXPECT_EQ(b.Count(), 3u);
  Recorder r;
  ASSERT_TRUE(b.Iterate(r).ok());
  EXPECT_EQ(r.log, "Put(a,1)Delete(b)Put(c,)");
}

TEST(WriteBatch, ClearReinicia) {
  WriteBatch b;
  b.Put("a", "1");
  b.Clear();
  EXPECT_EQ(b.Count(), 0u);
}

TEST(WriteBatch, InsertaConSecuenciasConsecutivas) {
  WriteBatch b;
  b.Put("a", "1");
  b.Put("a", "2");
  b.Delete("b");
  WriteBatchInternal::SetSequence(&b, 100);
  MemTable mem;
  ASSERT_TRUE(WriteBatchInternal::InsertInto(b, &mem).ok());
  std::string v;
  ASSERT_EQ(mem.Get("a", 100, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(v, "1");
  ASSERT_EQ(mem.Get("a", 101, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(v, "2");
  EXPECT_EQ(mem.Get("b", 102, &v), MemTable::LookupResult::kDeleted);
}

TEST(WriteBatch, ContenidoTruncadoEsCorrupcion) {
  WriteBatch b;
  b.Put("clave", "valor");
  const std::string full(WriteBatchInternal::Contents(b));
  WriteBatch broken;
  ASSERT_TRUE(WriteBatchInternal::SetContents(&broken, full.substr(0, full.size() - 2)).ok());
  Recorder r;
  EXPECT_TRUE(broken.Iterate(r).IsCorruption());
  EXPECT_TRUE(WriteBatchInternal::SetContents(&broken, "corto").IsCorruption());
}

}  // namespace
}  // namespace stratakv
