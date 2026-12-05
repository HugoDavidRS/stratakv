#pragma once

// Protocolo RESP2 (el de Redis), suficiente para que redis-cli y las
// bibliotecas cliente de Redis hablen con el servidor.
//
// Peticiones: arreglo de cadenas "bulk"
//   *2\r\n$3\r\nGET\r\n$4\r\nclave\r\n
// o comandos "en línea" separados por espacios (útil con telnet):
//   GET clave\r\n

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace stratakv::resp {

using Command = std::vector<std::string>;

// Analizador incremental: se le van dando bytes según llegan del socket y
// entrega los comandos completos. Tolera que un comando llegue partido en
// cualquier punto.
class Parser {
 public:
  struct Limits {
    std::size_t max_bulk_bytes = 64u << 20;
    std::size_t max_args = 1u << 20;
    std::size_t max_inline_bytes = 64u << 10;
  };

  Parser() = default;
  explicit Parser(Limits limits) : limits_(limits) {}

  void Feed(std::string_view data) { buffer_.append(data); }

  // Devuelve el siguiente comando completo, o nullopt si faltan bytes.
  // Si los datos violan el protocolo, error() deja de estar vacío y el
  // servidor debe cerrar la conexión.
  std::optional<Command> Next();

  [[nodiscard]] const std::string& error() const { return error_; }
  [[nodiscard]] std::size_t buffered() const { return buffer_.size() - pos_; }

 private:
  std::optional<Command> ParseArray();
  std::optional<Command> ParseInline();
  // Lee una línea terminada en \r\n a partir de *pos; false si falta.
  bool ReadLine(std::size_t* pos, std::string_view* line) const;
  void Compact();
  void Fail(std::string msg);

  Limits limits_;
  std::string buffer_;
  std::size_t pos_ = 0;
  std::string error_;
};

// Codificación de respuestas.
std::string SimpleString(std::string_view s);
std::string Error(std::string_view msg);
std::string Integer(std::int64_t n);
std::string Bulk(std::string_view s);
std::string NullBulk();
std::string ArrayHeader(std::size_t n);
std::string Array(const std::vector<std::string>& items);  // arreglo de bulks

// Codifica una petición como arreglo de bulks (lo usa el cliente).
std::string EncodeCommand(const Command& args);

// Respuesta decodificada (lo usa el cliente).
struct Reply {
  enum class Type { kSimple, kError, kInteger, kBulk, kNil, kArray } type = Type::kNil;
  std::string str;
  std::int64_t integer = 0;
  std::vector<Reply> elements;
};

// Decodifica una respuesta completa al inicio de `data`. Devuelve los bytes
// consumidos, 0 si faltan bytes o -1 si el formato es inválido.
long long ParseReply(std::string_view data, Reply* reply);

}  // namespace stratakv::resp
