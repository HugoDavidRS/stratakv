#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "db/format.h"
#include "stratakv/options.h"
#include "table/block_builder.h"
#include "table/bloom.h"
#include "table/format.h"
#include "util/file.h"

namespace stratakv {

// Escribe un SSTable de forma secuencial. Las claves deben llegar en orden
// estrictamente creciente y sin repetirse.
class TableBuilder {
 public:
  TableBuilder(const Options& options, WritableFile* file);

  void Add(std::string_view key, ValueType type, std::string_view value);
  // Escribe filtro, índice y pie. No cierra el archivo.
  [[nodiscard]] Status Finish();

  [[nodiscard]] std::uint64_t NumEntries() const { return entries_; }
  // Tamaño escrito hasta ahora (incluye el bloque en construcción).
  [[nodiscard]] std::uint64_t FileSize() const {
    return offset_ + (data_block_.Empty() ? 0 : data_block_.CurrentSizeEstimate());
  }
  [[nodiscard]] const std::string& smallest() const { return smallest_; }
  [[nodiscard]] const std::string& largest() const { return largest_; }
  [[nodiscard]] const Status& status() const { return status_; }

 private:
  void FlushDataBlock();
  BlockHandle WriteBlock(std::string_view contents);

  const Options& options_;
  WritableFile* file_;
  std::uint64_t offset_ = 0;
  BlockBuilder data_block_;
  BlockBuilder index_block_;
  BloomFilterBuilder filter_;
  std::string value_buf_;
  std::string smallest_;
  std::string largest_;
  std::uint64_t entries_ = 0;
  Status status_;
};

}  // namespace stratakv
