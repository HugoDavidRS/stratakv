#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "db/format.h"
#include "stratakv/options.h"
#include "table/block.h"
#include "table/block_cache.h"
#include "util/file.h"

namespace stratakv {

// Contadores que comparten todas las tablas de una base.
struct TableStats {
  std::atomic<std::uint64_t> bloom_negatives{0};
};

// SSTable abierto para lectura. Inmutable y seguro entre hilos. Mantiene en
// memoria el índice y el filtro; los bloques de datos se leen bajo demanda y
// pasan por la caché.
class Table : public std::enable_shared_from_this<Table> {
 public:
  [[nodiscard]] static Status Open(std::uint64_t file_number,
                                   std::unique_ptr<RandomAccessFile> file, BlockCache* cache,
                                   TableStats* stats, std::shared_ptr<Table>* table);

  enum class LookupResult { kNotPresent, kFound, kDeleted };
  [[nodiscard]] Status Get(const ReadOptions& options, std::string_view key, LookupResult* result,
                           std::string* value) const;

  [[nodiscard]] std::unique_ptr<InternalIterator> NewIterator(const ReadOptions& options) const;

  [[nodiscard]] std::uint64_t file_number() const { return file_number_; }
  [[nodiscard]] std::uint64_t file_size() const { return file_->Size(); }

  // Obtiene un bloque de datos por su handle (codificado en el índice).
  [[nodiscard]] Status ReadDataBlock(const ReadOptions& options, std::string_view encoded_handle,
                                     std::shared_ptr<const Block>* block) const;

 private:
  Table(std::uint64_t file_number, std::unique_ptr<RandomAccessFile> file, BlockCache* cache,
        TableStats* stats);

  std::uint64_t file_number_;
  std::unique_ptr<RandomAccessFile> file_;
  BlockCache* cache_;
  TableStats* stats_;
  std::unique_ptr<Block> index_;
  std::string filter_;
};

// Decodifica el valor guardado en un bloque de datos: tipo + valor.
[[nodiscard]] bool DecodeTableValue(std::string_view raw, ValueType* type, std::string_view* value);

}  // namespace stratakv
