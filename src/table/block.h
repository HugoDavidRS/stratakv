#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "stratakv/status.h"

namespace stratakv {

// Bloque ya leído y validado. Inmutable: varios hilos pueden iterarlo a la vez.
class Block {
 public:
  explicit Block(std::string contents);

  [[nodiscard]] std::size_t size() const { return data_.size(); }
  [[nodiscard]] const Status& status() const { return status_; }

  // Iterador crudo sobre (clave, valor) del bloque.
  class Iter {
   public:
    explicit Iter(const Block* block);

    [[nodiscard]] bool Valid() const { return current_ < restarts_offset_; }
    void SeekToFirst();
    // Primera clave >= target.
    void Seek(std::string_view target);
    void Next();

    [[nodiscard]] std::string_view key() const { return key_; }
    [[nodiscard]] std::string_view value() const { return value_; }
    [[nodiscard]] const Status& status() const { return status_; }

   private:
    [[nodiscard]] std::uint32_t RestartPoint(std::uint32_t index) const;
    void SeekToRestartPoint(std::uint32_t index);
    // Decodifica la entrada que empieza en next_; false si se acabó o hay daño.
    bool ParseNextEntry();
    void MarkCorrupted();

    const char* data_;
    std::uint32_t restarts_offset_;
    std::uint32_t num_restarts_;
    std::uint32_t current_;  // posición de la entrada actual
    std::uint32_t next_;     // posición de la entrada siguiente
    std::string key_;
    std::string_view value_;
    Status status_;
  };

 private:
  std::string data_;
  std::uint32_t restarts_offset_ = 0;
  std::uint32_t num_restarts_ = 0;
  Status status_;
};

}  // namespace stratakv
