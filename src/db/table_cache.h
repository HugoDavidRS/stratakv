#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "table/block_cache.h"
#include "table/table.h"

namespace stratakv {

std::filesystem::path TableFileName(const std::filesystem::path& dir, std::uint64_t number);
std::filesystem::path LogFileName(const std::filesystem::path& dir, std::uint64_t number);

// Mantiene abiertos los SSTables en uso (índice y filtro ya cargados) para
// no releer el pie y el índice en cada lectura.
class TableCache {
 public:
  TableCache(std::filesystem::path dir, BlockCache* block_cache, TableStats* stats)
      : dir_(std::move(dir)), block_cache_(block_cache), stats_(stats) {}

  [[nodiscard]] Status Get(std::uint64_t file_number, std::shared_ptr<Table>* table);
  // Cierra la tabla y descarta sus bloques de la caché.
  void Evict(std::uint64_t file_number);

 private:
  std::filesystem::path dir_;
  BlockCache* block_cache_;
  TableStats* stats_;
  std::mutex mu_;
  std::unordered_map<std::uint64_t, std::shared_ptr<Table>> tables_;
};

}  // namespace stratakv
