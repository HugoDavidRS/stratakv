#include "table/table_builder.h"

#include <cassert>

#include "table/format.h"
#include "util/coding.h"
#include "util/crc32c.h"

namespace stratakv {

TableBuilder::TableBuilder(const Options& options, WritableFile* file)
    : options_(options),
      file_(file),
      data_block_(options.block_restart_interval),
      // El índice tiene pocas entradas y se busca de forma binaria: conviene
      // que cada entrada sea un punto de reinicio.
      index_block_(1),
      filter_(options.bloom_bits_per_key) {}

void TableBuilder::Add(std::string_view key, ValueType type, std::string_view value) {
  if (!status_.ok()) return;
  assert(entries_ == 0 || key > std::string_view(largest_));
  if (entries_ == 0) smallest_.assign(key);
  largest_.assign(key);

  value_buf_.clear();
  value_buf_.push_back(static_cast<char>(type));
  value_buf_.append(value);
  data_block_.Add(key, value_buf_);
  filter_.AddKey(key);
  ++entries_;

  if (data_block_.CurrentSizeEstimate() >= options_.block_bytes) FlushDataBlock();
}

void TableBuilder::FlushDataBlock() {
  if (data_block_.Empty() || !status_.ok()) return;
  const std::string last_key(data_block_.LastKey());
  const BlockHandle handle = WriteBlock(data_block_.Finish());
  data_block_.Reset();
  std::string encoded;
  handle.EncodeTo(&encoded);
  index_block_.Add(last_key, encoded);
}

BlockHandle TableBuilder::WriteBlock(std::string_view contents) {
  BlockHandle handle{offset_, contents.size()};
  char trailer[kBlockTrailerSize];
  trailer[0] = 0;  // sin compresión
  std::uint32_t crc = crc32c::Value(contents);
  crc = crc32c::Extend(crc, trailer, 1);
  EncodeFixed32(trailer + 1, crc32c::Mask(crc));

  status_ = file_->Append(contents);
  if (status_.ok()) status_ = file_->Append(std::string_view(trailer, kBlockTrailerSize));
  if (status_.ok()) offset_ += contents.size() + kBlockTrailerSize;
  return handle;
}

Status TableBuilder::Finish() {
  FlushDataBlock();
  Footer footer;
  const std::string filter = filter_.Finish();
  footer.filter = WriteBlock(filter);
  footer.index = WriteBlock(index_block_.Finish());
  if (!status_.ok()) return status_;
  std::string encoded;
  footer.EncodeTo(&encoded);
  status_ = file_->Append(encoded);
  if (status_.ok()) offset_ += encoded.size();
  return status_;
}

}  // namespace stratakv
