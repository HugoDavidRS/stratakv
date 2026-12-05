#include <gtest/gtest.h>

#include <atomic>
#include <thread>

#include "db_fixture.h"

namespace stratakv {
namespace {

using ConcurrencyTest = test::DbFixture;

// Cada escritor tiene su propio rango de claves y escribe valores crecientes.
// Los lectores verifican que nunca vean un valor que retroceda en el tiempo,
// mientras flushes y compactaciones corren de fondo.
TEST_F(ConcurrencyTest, EscritoresYLectoresSimultaneos) {
  Open();
  constexpr int kWriters = 3;
  constexpr int kReaders = 3;
  constexpr int kKeysPerWriter = 200;
  constexpr int kRounds = 40;
  std::atomic<bool> done{false};
  std::atomic<int> errors{0};

  std::vector<std::thread> threads;
  for (int w = 0; w < kWriters; ++w) {
    threads.emplace_back([&, w] {
      for (int round = 1; round <= kRounds; ++round) {
        for (int k = 0; k < kKeysPerWriter; ++k) {
          const std::string key =
              "w" + std::to_string(w) + "-" + test::Key(static_cast<std::uint64_t>(k));
          char value[16];
          std::snprintf(value, sizeof(value), "%08d", round);
          if (!db_->Put({}, key, value).ok()) ++errors;
        }
      }
    });
  }
  for (int r = 0; r < kReaders; ++r) {
    threads.emplace_back([&, r] {
      std::vector<int> last_seen(kWriters * kKeysPerWriter, 0);
      std::uint64_t i = static_cast<std::uint64_t>(r);
      while (!done) {
        const int w = static_cast<int>(i % kWriters);
        const int k = static_cast<int>((i / kWriters) % kKeysPerWriter);
        ++i;
        std::string v;
        const Status s = db_->Get(
            {}, "w" + std::to_string(w) + "-" + test::Key(static_cast<std::uint64_t>(k)), &v);
        if (s.IsNotFound()) continue;
        if (!s.ok()) {
          ++errors;
          continue;
        }
        const int round = std::stoi(v);
        int& seen = last_seen[static_cast<std::size_t>(w * kKeysPerWriter + k)];
        if (round < seen) ++errors;  // retrocedió
        seen = round;
      }
    });
  }
  // También un iterador que recorre todo una y otra vez.
  threads.emplace_back([&] {
    while (!done) {
      auto it = db_->NewIterator({});
      std::string prev;
      bool first = true;
      for (it->SeekToFirst(); it->Valid(); it->Next()) {
        if (!first && std::string(it->key()) <= prev) ++errors;
        prev.assign(it->key());
        first = false;
      }
      if (!it->status().ok()) ++errors;
    }
  });

  for (int w = 0; w < kWriters; ++w) threads[static_cast<std::size_t>(w)].join();
  done = true;
  for (std::size_t t = kWriters; t < threads.size(); ++t) threads[t].join();

  EXPECT_EQ(errors.load(), 0);
  ASSERT_TRUE(db_->Flush().ok());
  for (int w = 0; w < kWriters; ++w) {
    for (int k = 0; k < kKeysPerWriter; k += 17) {
      char expected[16];
      std::snprintf(expected, sizeof(expected), "%08d", kRounds);
      EXPECT_EQ(Get("w" + std::to_string(w) + "-" + test::Key(static_cast<std::uint64_t>(k))),
                expected);
    }
  }
  EXPECT_GT(db_->GetStats().compactions + db_->GetStats().trivial_moves, 0u);
}

TEST_F(ConcurrencyTest, LotesSonAtomicosParaLosLectores) {
  Open();
  std::atomic<bool> done{false};
  std::atomic<int> torn{0};
  std::thread writer([&] {
    for (int i = 0; i < 3000; ++i) {
      WriteBatch b;
      const std::string v = std::to_string(i);
      b.Put("x", v);
      b.Put("y", v);
      ASSERT_TRUE(db_->Write({}, b).ok());
    }
    done = true;
  });
  std::thread reader([&] {
    while (!done) {
      auto it = db_->NewIterator({});
      it->Seek("x");
      if (!it->Valid()) continue;
      const std::string x(it->value());
      it->Next();
      if (!it->Valid() || it->value() != x) ++torn;
    }
  });
  writer.join();
  reader.join();
  EXPECT_EQ(torn.load(), 0);
}

}  // namespace
}  // namespace stratakv
