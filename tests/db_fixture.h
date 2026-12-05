#pragma once

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "stratakv/db.h"
#include "test_util.h"

namespace stratakv::test {

// Opciones diminutas para que pocas escrituras ya provoquen flushes,
// compactaciones y varios niveles.
inline Options TinyOptions() {
  Options o;
  o.memtable_bytes = 32 << 10;
  o.block_bytes = 1 << 10;
  o.target_file_bytes = 32 << 10;
  o.l0_compaction_trigger = 2;
  o.l0_stop_writes_trigger = 8;
  o.l1_max_bytes = 128 << 10;
  o.level_multiplier = 4;
  o.block_cache_bytes = 256 << 10;
  return o;
}

class DbFixture : public ::testing::Test {
 protected:
  void Open() {
    db_.reset();
    const Status s = DB::Open(options_, dir_.path(), &db_);
    ASSERT_TRUE(s.ok()) << s.ToString();
  }

  std::string Get(std::string_view key) {
    std::string value;
    const Status s = db_->Get(ReadOptions{}, key, &value);
    if (s.IsNotFound()) return "NOT_FOUND";
    if (!s.ok()) return "ERROR: " + s.ToString();
    return value;
  }

  // "k1=v1 k2=v2 " con todo el contenido visible.
  std::string Scan() {
    std::string out;
    auto it = db_->NewIterator(ReadOptions{});
    for (it->SeekToFirst(); it->Valid(); it->Next()) {
      out += std::string(it->key()) + "=" + std::string(it->value()) + " ";
    }
    EXPECT_TRUE(it->status().ok()) << it->status().ToString();
    return out;
  }

  TempDir dir_;
  Options options_ = TinyOptions();
  std::unique_ptr<DB> db_;
};

}  // namespace stratakv::test
