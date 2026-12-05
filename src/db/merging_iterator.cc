#include "db/merging_iterator.h"

#include <algorithm>
#include <string>

namespace stratakv {
namespace {

class MergingIterator final : public InternalIterator {
 public:
  explicit MergingIterator(std::vector<std::unique_ptr<InternalIterator>> children)
      : children_(std::move(children)) {
    heap_.reserve(children_.size());
  }

  [[nodiscard]] bool Valid() const override { return !heap_.empty(); }

  void SeekToFirst() override {
    for (auto& c : children_) c->SeekToFirst();
    RebuildHeap();
  }

  void Seek(std::string_view target) override {
    for (auto& c : children_) c->Seek(target);
    RebuildHeap();
  }

  void Next() override {
    // Avanza todas las fuentes que están en la clave actual: la ganadora y
    // las versiones viejas que quedaron tapadas.
    const std::string current(Top()->key());
    while (!heap_.empty() && Top()->key() == current) {
      std::pop_heap(heap_.begin(), heap_.end(), Greater{this});
      const std::size_t idx = heap_.back();
      heap_.pop_back();
      children_[idx]->Next();
      if (children_[idx]->Valid()) {
        heap_.push_back(idx);
        std::push_heap(heap_.begin(), heap_.end(), Greater{this});
      }
    }
  }

  [[nodiscard]] std::string_view key() const override { return Top()->key(); }
  [[nodiscard]] ValueType type() const override { return Top()->type(); }
  [[nodiscard]] std::string_view value() const override { return Top()->value(); }

  [[nodiscard]] Status status() const override {
    for (const auto& c : children_) {
      if (Status s = c->status(); !s.ok()) return s;
    }
    return Status::Ok();
  }

 private:
  // Comparador para un montículo mínimo: menor clave primero y, si empatan,
  // la fuente más nueva (índice menor).
  struct Greater {
    const MergingIterator* self;
    bool operator()(std::size_t a, std::size_t b) const {
      const int c = self->children_[a]->key().compare(self->children_[b]->key());
      if (c != 0) return c > 0;
      return a > b;
    }
  };

  [[nodiscard]] InternalIterator* Top() const { return children_[heap_.front()].get(); }

  void RebuildHeap() {
    heap_.clear();
    for (std::size_t i = 0; i < children_.size(); ++i) {
      if (children_[i]->Valid()) heap_.push_back(i);
    }
    std::make_heap(heap_.begin(), heap_.end(), Greater{this});
  }

  std::vector<std::unique_ptr<InternalIterator>> children_;
  std::vector<std::size_t> heap_;
};

}  // namespace

std::unique_ptr<InternalIterator> NewMergingIterator(
    std::vector<std::unique_ptr<InternalIterator>> children) {
  return std::make_unique<MergingIterator>(std::move(children));
}

}  // namespace stratakv
