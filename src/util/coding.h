#pragma once

// Codificación binaria portable: enteros fijos en little-endian y varints
// (7 bits por byte, el bit alto indica que sigue otro byte).

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace stratakv {

inline void EncodeFixed32(char* dst, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) dst[i] = static_cast<char>((v >> (8 * i)) & 0xff);
}

inline void EncodeFixed64(char* dst, std::uint64_t v) {
  for (int i = 0; i < 8; ++i) dst[i] = static_cast<char>((v >> (8 * i)) & 0xff);
}

inline std::uint32_t DecodeFixed32(const char* p) {
  std::uint32_t v = 0;
  for (int i = 0; i < 4; ++i)
    v |= static_cast<std::uint32_t>(static_cast<unsigned char>(p[i])) << (8 * i);
  return v;
}

inline std::uint64_t DecodeFixed64(const char* p) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i)
    v |= static_cast<std::uint64_t>(static_cast<unsigned char>(p[i])) << (8 * i);
  return v;
}

void PutFixed32(std::string* dst, std::uint32_t v);
void PutFixed64(std::string* dst, std::uint64_t v);
void PutVarint32(std::string* dst, std::uint32_t v);
void PutVarint64(std::string* dst, std::uint64_t v);
// Escribe varint(longitud) seguido de los bytes.
void PutLengthPrefixed(std::string* dst, std::string_view value);

// Escribe el varint en dst (que debe tener al menos 10 bytes) y devuelve el
// puntero al byte siguiente.
char* EncodeVarint64(char* dst, std::uint64_t v);
int VarintLength(std::uint64_t v);

// Las funciones Get* consumen bytes del inicio de `input`. Devuelven false si
// los datos están truncados o el varint es demasiado largo.
bool GetFixed32(std::string_view* input, std::uint32_t* v);
bool GetFixed64(std::string_view* input, std::uint64_t* v);
bool GetVarint32(std::string_view* input, std::uint32_t* v);
bool GetVarint64(std::string_view* input, std::uint64_t* v);
bool GetLengthPrefixed(std::string_view* input, std::string_view* result);

// Versión de bajo nivel sobre punteros: devuelve nullptr si falla.
const char* DecodeVarint32(const char* p, const char* limit, std::uint32_t* v);
const char* DecodeVarint64(const char* p, const char* limit, std::uint64_t* v);

}  // namespace stratakv
