#pragma once

#include <memory>
#include <string_view>

#include "stratakv/status.h"
#include "util/file.h"

namespace stratakv::wal {

class Writer {
 public:
  explicit Writer(std::unique_ptr<WritableFile> file) : file_(std::move(file)) {}

  // Agrega un registro. Si sync es true hace fsync antes de volver; si no,
  // al menos lo entrega al sistema operativo para que sobreviva si el proceso
  // muere.
  [[nodiscard]] Status AddRecord(std::string_view payload, bool sync);
  [[nodiscard]] Status Close() { return file_->Close(); }
  [[nodiscard]] std::uint64_t Size() const { return file_->Size(); }

 private:
  std::unique_ptr<WritableFile> file_;
};

}  // namespace stratakv::wal
