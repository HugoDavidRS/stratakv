#include "table/format.h"

#include "util/coding.h"
#include "util/crc32c.h"

namespace stratakv {

void BlockHandle::EncodeTo(std::string* dst) const {
  PutVarint64(dst, offset);
  PutVarint64(dst, size);
}

bool BlockHandle::DecodeFrom(std::string_view* input) {
  return GetVarint64(input, &offset) && GetVarint64(input, &size);
}

void Footer::EncodeTo(std::string* dst) const {
  PutFixed64(dst, filter.offset);
  PutFixed64(dst, filter.size);
  PutFixed64(dst, index.offset);
  PutFixed64(dst, index.size);
  PutFixed64(dst, kTableMagic);
}

Status Footer::DecodeFrom(std::string_view input) {
  if (input.size() != kFooterSize) return Status::Corruption("pie de SSTable incompleto");
  std::uint64_t magic = 0;
  (void)GetFixed64(&input, &filter.offset);
  (void)GetFixed64(&input, &filter.size);
  (void)GetFixed64(&input, &index.offset);
  (void)GetFixed64(&input, &index.size);
  (void)GetFixed64(&input, &magic);
  if (magic != kTableMagic) return Status::Corruption("no es un SSTable (número mágico)");
  return Status::Ok();
}

Status ReadBlock(const RandomAccessFile& file, const BlockHandle& handle, bool verify_checksum,
                 std::string* contents) {
  const std::uint64_t n = handle.size + kBlockTrailerSize;
  if (handle.offset + n > file.Size()) return Status::Corruption("bloque fuera del archivo");
  contents->resize(n);
  std::string_view got;
  if (Status s = file.Read(handle.offset, n, contents->data(), &got); !s.ok()) return s;
  if (got.size() != n) return Status::Corruption("lectura de bloque incompleta");

  const char* trailer = contents->data() + handle.size;
  if (trailer[0] != 0) return Status::Corruption("tipo de compresión desconocido");
  if (verify_checksum) {
    const std::uint32_t expected = crc32c::Unmask(DecodeFixed32(trailer + 1));
    const std::uint32_t actual = crc32c::Value(contents->data(), handle.size + 1);
    if (expected != actual) return Status::Corruption("CRC de bloque no coincide");
  }
  contents->resize(handle.size);
  return Status::Ok();
}

}  // namespace stratakv
