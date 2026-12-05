#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "stratakv/status.h"
#include "util/file.h"

namespace stratakv::wal {

class Reader {
 public:
  explicit Reader(std::unique_ptr<RandomAccessFile> file) : file_(std::move(file)) {}

  // Lee el siguiente registro válido en *record. Devuelve false al llegar al
  // final o al primer registro dañado; en ese caso dropped_bytes() dice
  // cuántos bytes se descartaron y status() si hubo un error de E/S.
  bool ReadRecord(std::string* record);

  [[nodiscard]] std::uint64_t dropped_bytes() const { return dropped_bytes_; }
  [[nodiscard]] const Status& status() const { return status_; }

 private:
  std::unique_ptr<RandomAccessFile> file_;
  std::uint64_t offset_ = 0;
  std::uint64_t dropped_bytes_ = 0;
  Status status_;
};

}  // namespace stratakv::wal
