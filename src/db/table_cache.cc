#include "db/table_cache.h"

#include <cstdio>

namespace stratakv {
namespace {

std::filesystem::path NumberedFile(const std::filesystem::path& dir, std::uint64_t number,
                                   const char* suffix) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%06llu.%s", static_cast<unsigned long long>(number), suffix);
  return dir / buf;
}

}  // namespace

std::filesystem::path TableFileName(const std::filesystem::path& dir, std::uint64_t number) {
  return NumberedFile(dir, number, "sst");
}

std::filesystem::path LogFileName(const std::filesystem::path& dir, std::uint64_t number) {
  return NumberedFile(dir, number, "log");
}

Status TableCache::Get(std::uint64_t file_number, std::shared_ptr<Table>* table) {
  {
    std::lock_guard lock(mu_);
    if (auto it = tables_.find(file_number); it != tables_.end()) {
      *table = it->second;
      return Status::Ok();
    }
  }
  // Se abre fuera del candado: abrir lee el disco. Si dos hilos abren la misma
  // tabla a la vez, se queda la primera que llegue al mapa.
  std::unique_ptr<RandomAccessFile> file;
  if (Status s = RandomAccessFile::Open(TableFileName(dir_, file_number), &file); !s.ok()) {
    return s;
  }
  std::shared_ptr<Table> opened;
  if (Status s = Table::Open(file_number, std::move(file), block_cache_, stats_, &opened);
      !s.ok()) {
    return s;
  }
  std::lock_guard lock(mu_);
  auto [it, inserted] = tables_.emplace(file_number, std::move(opened));
  *table = it->second;
  return Status::Ok();
}

void TableCache::Evict(std::uint64_t file_number) {
  {
    std::lock_guard lock(mu_);
    tables_.erase(file_number);
  }
  if (block_cache_ != nullptr) block_cache_->EraseFile(file_number);
}

}  // namespace stratakv
