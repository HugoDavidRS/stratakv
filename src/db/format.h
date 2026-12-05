#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "stratakv/status.h"

namespace stratakv {

// Tipo de cada entrada. Un borrado se guarda como una "lápida" que tapa las
// versiones viejas de la clave en niveles más profundos hasta que una
// compactación llega al último nivel y la elimina.
enum class ValueType : std::uint8_t { kDeletion = 0, kValue = 1 };

using SequenceNumber = std::uint64_t;
// La secuencia ocupa 56 bits; el byte bajo de la etiqueta guarda el tipo.
inline constexpr SequenceNumber kMaxSequence = (SequenceNumber{1} << 56) - 1;

inline std::uint64_t PackTag(SequenceNumber seq, ValueType type) {
  return (seq << 8) | static_cast<std::uint8_t>(type);
}

// Iterador interno: además de clave y valor expone el tipo, para que las
// capas de arriba vean las lápidas y decidan qué hacer con ellas. Cada fuente
// (memtable o SSTable) entrega a lo sumo una entrada por clave.
class InternalIterator {
 public:
  InternalIterator() = default;
  InternalIterator(const InternalIterator&) = delete;
  InternalIterator& operator=(const InternalIterator&) = delete;
  virtual ~InternalIterator() = default;

  [[nodiscard]] virtual bool Valid() const = 0;
  virtual void SeekToFirst() = 0;
  virtual void Seek(std::string_view target) = 0;
  virtual void Next() = 0;
  [[nodiscard]] virtual std::string_view key() const = 0;
  [[nodiscard]] virtual ValueType type() const = 0;
  [[nodiscard]] virtual std::string_view value() const = 0;
  [[nodiscard]] virtual Status status() const = 0;
};

// Iterador vacío, opcionalmente con un error.
class EmptyIterator final : public InternalIterator {
 public:
  explicit EmptyIterator(Status s = Status::Ok()) : status_(std::move(s)) {}
  [[nodiscard]] bool Valid() const override { return false; }
  void SeekToFirst() override {}
  void Seek(std::string_view) override {}
  void Next() override {}
  [[nodiscard]] std::string_view key() const override { return {}; }
  [[nodiscard]] ValueType type() const override { return ValueType::kValue; }
  [[nodiscard]] std::string_view value() const override { return {}; }
  [[nodiscard]] Status status() const override { return status_; }

 private:
  Status status_;
};

}  // namespace stratakv
