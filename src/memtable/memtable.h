#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <string_view>

#include "db/format.h"
#include "memtable/skiplist.h"
#include "util/arena.h"

namespace stratakv {

// Tabla en memoria con las escrituras más recientes. Guarda cada versión de
// una clave con su número de secuencia, ordenadas por clave ascendente y
// secuencia descendente, de modo que la primera entrada de una clave es la
// más nueva.
//
// Formato de cada entrada dentro de la Arena:
//   varint32 largo_clave | clave | fijo64 (secuencia << 8 | tipo) |
//   varint32 largo_valor | valor
class MemTable {
 public:
  MemTable();
  MemTable(const MemTable&) = delete;
  MemTable& operator=(const MemTable&) = delete;

  // Un solo hilo a la vez.
  void Add(SequenceNumber seq, ValueType type, std::string_view key, std::string_view value);

  enum class LookupResult { kNotPresent, kFound, kDeleted };
  // Busca la versión más nueva con secuencia <= snapshot.
  LookupResult Get(std::string_view key, SequenceNumber snapshot, std::string* value) const;

  // Iterador que entrega una sola entrada por clave: la más nueva con
  // secuencia <= snapshot. Las lápidas se entregan con type() == kDeletion.
  [[nodiscard]] std::unique_ptr<InternalIterator> NewIterator(SequenceNumber snapshot) const;

  [[nodiscard]] std::size_t ApproximateMemoryUsage() const { return arena_.MemoryUsage(); }
  [[nodiscard]] bool Empty() const { return entries_.load(std::memory_order_acquire) == 0; }
  [[nodiscard]] std::uint64_t Entries() const { return entries_.load(std::memory_order_acquire); }

 private:
  struct KeyComparator {
    int operator()(const char* a, const char* b) const;
  };
  using Table = SkipList<const char*, KeyComparator>;
  friend class MemTableIterator;

  Arena arena_;
  Table table_;
  std::atomic<std::uint64_t> entries_{0};
};

}  // namespace stratakv
