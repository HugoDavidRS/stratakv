#include "util/coding.h"

namespace stratakv {

void PutFixed32(std::string* dst, std::uint32_t v) {
  char buf[4];
  EncodeFixed32(buf, v);
  dst->append(buf, sizeof(buf));
}

void PutFixed64(std::string* dst, std::uint64_t v) {
  char buf[8];
  EncodeFixed64(buf, v);
  dst->append(buf, sizeof(buf));
}

char* EncodeVarint64(char* dst, std::uint64_t v) {
  auto* p = reinterpret_cast<unsigned char*>(dst);
  while (v >= 0x80) {
    *p++ = static_cast<unsigned char>(v | 0x80);
    v >>= 7;
  }
  *p++ = static_cast<unsigned char>(v);
  return reinterpret_cast<char*>(p);
}

int VarintLength(std::uint64_t v) {
  int len = 1;
  while (v >= 0x80) {
    v >>= 7;
    ++len;
  }
  return len;
}

void PutVarint32(std::string* dst, std::uint32_t v) { PutVarint64(dst, v); }

void PutVarint64(std::string* dst, std::uint64_t v) {
  char buf[10];
  char* end = EncodeVarint64(buf, v);
  dst->append(buf, static_cast<std::size_t>(end - buf));
}

void PutLengthPrefixed(std::string* dst, std::string_view value) {
  PutVarint32(dst, static_cast<std::uint32_t>(value.size()));
  dst->append(value.data(), value.size());
}

const char* DecodeVarint64(const char* p, const char* limit, std::uint64_t* v) {
  std::uint64_t result = 0;
  for (int shift = 0; shift <= 63 && p < limit; shift += 7) {
    const auto byte = static_cast<std::uint64_t>(static_cast<unsigned char>(*p++));
    result |= (byte & 0x7f) << shift;
    if ((byte & 0x80) == 0) {
      *v = result;
      return p;
    }
  }
  return nullptr;
}

const char* DecodeVarint32(const char* p, const char* limit, std::uint32_t* v) {
  std::uint64_t wide = 0;
  const char* q = DecodeVarint64(p, limit, &wide);
  if (q == nullptr || wide > UINT32_MAX) return nullptr;
  *v = static_cast<std::uint32_t>(wide);
  return q;
}

bool GetFixed32(std::string_view* input, std::uint32_t* v) {
  if (input->size() < 4) return false;
  *v = DecodeFixed32(input->data());
  input->remove_prefix(4);
  return true;
}

bool GetFixed64(std::string_view* input, std::uint64_t* v) {
  if (input->size() < 8) return false;
  *v = DecodeFixed64(input->data());
  input->remove_prefix(8);
  return true;
}

bool GetVarint32(std::string_view* input, std::uint32_t* v) {
  const char* begin = input->data();
  const char* q = DecodeVarint32(begin, begin + input->size(), v);
  if (q == nullptr) return false;
  input->remove_prefix(static_cast<std::size_t>(q - begin));
  return true;
}

bool GetVarint64(std::string_view* input, std::uint64_t* v) {
  const char* begin = input->data();
  const char* q = DecodeVarint64(begin, begin + input->size(), v);
  if (q == nullptr) return false;
  input->remove_prefix(static_cast<std::size_t>(q - begin));
  return true;
}

bool GetLengthPrefixed(std::string_view* input, std::string_view* result) {
  std::uint32_t len = 0;
  std::string_view copy = *input;
  if (!GetVarint32(&copy, &len) || copy.size() < len) return false;
  *result = copy.substr(0, len);
  copy.remove_prefix(len);
  *input = copy;
  return true;
}

}  // namespace stratakv
