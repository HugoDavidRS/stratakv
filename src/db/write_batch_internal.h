#pragma once

#include <string_view>

#include "db/format.h"
#include "memtable/memtable.h"
#include "stratakv/write_batch.h"

namespace stratakv {

// Acceso a la representación del lote que no forma parte de la API pública.
class WriteBatchInternal {
 public:
  static SequenceNumber Sequence(const WriteBatch& b);
  static void SetSequence(WriteBatch* b, SequenceNumber seq);
  static std::string_view Contents(const WriteBatch& b);
  static Status SetContents(WriteBatch* b, std::string_view contents);
  // Inserta cada operación en la memtable con secuencias consecutivas a
  // partir de Sequence(b).
  static Status InsertInto(const WriteBatch& b, MemTable* mem);
};

}  // namespace stratakv
