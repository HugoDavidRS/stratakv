#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "stratakv/status.h"

namespace stratakv {

// Conjunto de escrituras que se aplican de forma atómica: o entran todas o
// ninguna, porque se guardan en un solo registro del WAL.
//
// Formato interno (rep_):
//   secuencia fija64 | cuenta fija32 | operaciones...
//   operación = tipo (1 byte) | clave con longitud | [valor con longitud]
class WriteBatch {
 public:
  WriteBatch();

  void Put(std::string_view key, std::string_view value);
  void Delete(std::string_view key);
  void Clear();

  [[nodiscard]] std::uint32_t Count() const;
  [[nodiscard]] std::size_t ApproximateSize() const { return rep_.size(); }

  // Recorre las operaciones en orden.
  class Handler {
   public:
    virtual ~Handler() = default;
    virtual void Put(std::string_view key, std::string_view value) = 0;
    virtual void Delete(std::string_view key) = 0;
  };
  [[nodiscard]] Status Iterate(Handler& handler) const;

 private:
  friend class WriteBatchInternal;
  std::string rep_;
};

}  // namespace stratakv
