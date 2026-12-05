#pragma once

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "db/table_cache.h"
#include "db/version.h"
#include "memtable/memtable.h"
#include "stratakv/db.h"
#include "util/file.h"
#include "wal/log_writer.h"

namespace stratakv {

class DBImpl final : public DB {
 public:
  DBImpl(const Options& options, std::filesystem::path dir);
  ~DBImpl() override;

  [[nodiscard]] Status Recover();

  Status Put(const WriteOptions& options, std::string_view key, std::string_view value) override;
  Status Delete(const WriteOptions& options, std::string_view key) override;
  Status Write(const WriteOptions& options, const WriteBatch& batch) override;
  Status Get(const ReadOptions& options, std::string_view key, std::string* value) override;
  std::unique_ptr<Iterator> NewIterator(const ReadOptions& options) override;
  Status Flush() override;
  DbStats GetStats() override;

 private:
  struct Compaction {
    int level = 0;  // nivel de entrada; la salida va a level + 1
    std::vector<FilePtr> inputs[2];
    bool drop_tombstones = false;
    [[nodiscard]] bool IsTrivialMove() const {
      return level > 0 && inputs[0].size() == 1 && inputs[1].empty();
    }
  };

  // Todas requieren mu_ tomado (lock se suelta durante la E/S larga).
  Status MakeRoomForWrite(std::unique_lock<std::mutex>& lock, bool force);
  [[nodiscard]] bool NeedsCompaction() const;
  std::optional<Compaction> PickCompaction() const;
  Status FlushImmutable(std::unique_lock<std::mutex>& lock);
  Status RunCompaction(std::unique_lock<std::mutex>& lock, const Compaction& c);
  Status SaveManifest();
  void InstallVersion(std::shared_ptr<Version> v);
  void MarkObsolete(const FilePtr& f);
  void BackgroundLoop();

  // Sin candado: escribe un SSTable a partir de un iterador.
  Status BuildTable(InternalIterator* it, FilePtr* meta);
  Status WriteLevel0(MemTable* mem, std::shared_ptr<Version>* v);
  [[nodiscard]] std::uint64_t MaxBytesForLevel(int level) const;
  void DeleteObsoleteFiles(const std::vector<std::uint64_t>& live_logs);

  const Options options_;
  const std::filesystem::path dir_;
  std::unique_ptr<FileLock> lock_;
  BlockCache block_cache_;
  TableStats table_stats_;
  std::shared_ptr<TableCache> table_cache_;

  // Serializa a los escritores. Se toma antes que mu_.
  std::mutex write_mu_;

  // Protege el estado de abajo.
  mutable std::mutex mu_;
  std::condition_variable bg_cv_;    // hay trabajo para el hilo de fondo
  std::condition_variable done_cv_;  // el hilo de fondo terminó algo

  std::shared_ptr<MemTable> mem_;
  std::shared_ptr<MemTable> imm_;  // en proceso de volcarse a L0
  std::unique_ptr<wal::Writer> log_;
  std::uint64_t log_number_ = 0;
  // WAL que respalda a imm_ mientras no termine de volcarse a L0.
  std::uint64_t imm_log_number_ = 0;
  std::shared_ptr<const Version> current_;
  std::array<std::string, kNumLevels> compact_pointer_;
  SequenceNumber last_sequence_ = 0;
  std::atomic<std::uint64_t> next_file_number_{1};
  Status bg_error_;
  std::atomic<bool> shutting_down_{false};
  bool bg_busy_ = false;
  DbStats stats_;
  std::thread bg_thread_;
};

}  // namespace stratakv
