#include "table/block.h"

#include "util/coding.h"

namespace stratakv {

Block::Block(std::string contents) : data_(std::move(contents)) {
  if (data_.size() < sizeof(std::uint32_t)) {
    status_ = Status::Corruption("bloque demasiado corto");
    return;
  }
  num_restarts_ = DecodeFixed32(data_.data() + data_.size() - 4);
  const std::uint64_t max_restarts = (data_.size() - 4) / 4;
  if (num_restarts_ == 0 || num_restarts_ > max_restarts) {
    status_ = Status::Corruption("cantidad de reinicios inválida");
    num_restarts_ = 0;
    return;
  }
  restarts_offset_ =
      static_cast<std::uint32_t>(data_.size() - (std::size_t{1} + num_restarts_) * 4);
}

Block::Iter::Iter(const Block* block)
    : data_(block->data_.data()),
      restarts_offset_(block->restarts_offset_),
      num_restarts_(block->num_restarts_),
      current_(block->restarts_offset_),
      next_(block->restarts_offset_),
      status_(block->status_) {}

std::uint32_t Block::Iter::RestartPoint(std::uint32_t index) const {
  return DecodeFixed32(data_ + restarts_offset_ + std::size_t{index} * 4);
}

void Block::Iter::MarkCorrupted() {
  status_ = Status::Corruption("entrada de bloque dañada");
  current_ = next_ = restarts_offset_;
  key_.clear();
  value_ = {};
}

void Block::Iter::SeekToRestartPoint(std::uint32_t index) {
  key_.clear();
  next_ = RestartPoint(index);
  current_ = next_;
}

bool Block::Iter::ParseNextEntry() {
  current_ = next_;
  if (current_ >= restarts_offset_) {
    current_ = restarts_offset_;
    return false;
  }
  const char* p = data_ + current_;
  const char* limit = data_ + restarts_offset_;
  std::uint32_t shared = 0;
  std::uint32_t non_shared = 0;
  std::uint32_t value_len = 0;
  p = DecodeVarint32(p, limit, &shared);
  if (p != nullptr) p = DecodeVarint32(p, limit, &non_shared);
  if (p != nullptr) p = DecodeVarint32(p, limit, &value_len);
  if (p == nullptr || shared > key_.size() ||
      static_cast<std::uint64_t>(limit - p) < static_cast<std::uint64_t>(non_shared) + value_len) {
    MarkCorrupted();
    return false;
  }
  key_.resize(shared);
  key_.append(p, non_shared);
  value_ = std::string_view(p + non_shared, value_len);
  next_ = static_cast<std::uint32_t>((p + non_shared + value_len) - data_);
  return true;
}

void Block::Iter::SeekToFirst() {
  if (!status_.ok()) return;
  SeekToRestartPoint(0);
  ParseNextEntry();
}

void Block::Iter::Next() {
  if (!Valid()) return;
  ParseNextEntry();
}

void Block::Iter::Seek(std::string_view target) {
  if (!status_.ok()) return;
  // Búsqueda binaria sobre los reinicios: último reinicio cuya clave < target.
  std::uint32_t left = 0;
  std::uint32_t right = num_restarts_ - 1;
  while (left < right) {
    const std::uint32_t mid = (left + right + 1) / 2;
    const char* p = data_ + RestartPoint(mid);
    const char* limit = data_ + restarts_offset_;
    std::uint32_t shared = 0;
    std::uint32_t non_shared = 0;
    std::uint32_t value_len = 0;
    p = DecodeVarint32(p, limit, &shared);
    if (p != nullptr) p = DecodeVarint32(p, limit, &non_shared);
    if (p != nullptr) p = DecodeVarint32(p, limit, &value_len);
    if (p == nullptr || shared != 0 || static_cast<std::uint64_t>(limit - p) < non_shared) {
      MarkCorrupted();
      return;
    }
    if (std::string_view(p, non_shared) < target) {
      left = mid;
    } else {
      right = mid - 1;
    }
  }
  // Recorrido lineal desde ese reinicio.
  SeekToRestartPoint(left);
  while (ParseNextEntry()) {
    if (std::string_view(key_) >= target) return;
  }
}

}  // namespace stratakv
