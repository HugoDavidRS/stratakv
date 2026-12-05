#pragma once

#include <string_view>

#include "stratakv/status.h"

namespace stratakv {

// Iterador hacia adelante sobre pares clave-valor ordenados por clave
// (orden lexicográfico de bytes). Las vistas que devuelven key() y value()
// son válidas hasta la siguiente llamada que mueva el iterador.
class Iterator {
 public:
  Iterator() = default;
  Iterator(const Iterator&) = delete;
  Iterator& operator=(const Iterator&) = delete;
  virtual ~Iterator() = default;

  [[nodiscard]] virtual bool Valid() const = 0;
  virtual void SeekToFirst() = 0;
  // Se posiciona en la primera clave >= target.
  virtual void Seek(std::string_view target) = 0;
  virtual void Next() = 0;

  [[nodiscard]] virtual std::string_view key() const = 0;
  [[nodiscard]] virtual std::string_view value() const = 0;
  [[nodiscard]] virtual Status status() const = 0;
};

}  // namespace stratakv
