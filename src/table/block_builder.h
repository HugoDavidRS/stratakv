#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace stratakv {

// Arma un bloque con compresión de prefijos: cada entrada guarda solo la
// parte de la clave que difiere de la anterior. Cada `restart_interval`
// entradas se guarda la clave completa (punto de reinicio) para poder hacer
// búsqueda binaria.
//
// Entrada:  varint compartido | varint no_compartido | varint largo_valor |
//           sufijo de la clave | valor
// Final:    fijo32 por cada reinicio | fijo32 cantidad de reinicios
class BlockBuilder {
 public:
  explicit BlockBuilder(int restart_interval);

  // Las claves deben llegar en orden estrictamente creciente.
  void Add(std::string_view key, std::string_view value);
  std::string_view Finish();
  void Reset();

  [[nodiscard]] std::size_t CurrentSizeEstimate() const;
  [[nodiscard]] bool Empty() const { return buffer_.empty(); }
  [[nodiscard]] std::string_view LastKey() const { return last_key_; }

 private:
  int restart_interval_;
  std::string buffer_;
  std::vector<std::uint32_t> restarts_;
  int counter_ = 0;
  bool finished_ = false;
  std::string last_key_;
};

}  // namespace stratakv
