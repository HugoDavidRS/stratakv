#include "db/db_iter.h"

namespace stratakv {
namespace {

class DBIter final : public Iterator {
 public:
  DBIter(std::unique_ptr<InternalIterator> internal,
         std::vector<std::shared_ptr<const void>> keep_alive)
      : keep_alive_(std::move(keep_alive)), it_(std::move(internal)) {}

  [[nodiscard]] bool Valid() const override { return it_->Valid(); }

  void SeekToFirst() override {
    it_->SeekToFirst();
    SkipDeleted();
  }

  void Seek(std::string_view target) override {
    it_->Seek(target);
    SkipDeleted();
  }

  void Next() override {
    it_->Next();
    SkipDeleted();
  }

  [[nodiscard]] std::string_view key() const override { return it_->key(); }
  [[nodiscard]] std::string_view value() const override { return it_->value(); }
  [[nodiscard]] Status status() const override { return it_->status(); }

 private:
  void SkipDeleted() {
    while (it_->Valid() && it_->type() == ValueType::kDeletion) it_->Next();
  }

  // Se declara antes que it_ para destruirse después: el iterador interno
  // apunta a memoria que estos objetos mantienen viva.
  std::vector<std::shared_ptr<const void>> keep_alive_;
  std::unique_ptr<InternalIterator> it_;
};

}  // namespace

std::unique_ptr<Iterator> NewDBIterator(std::unique_ptr<InternalIterator> internal,
                                        std::vector<std::shared_ptr<const void>> keep_alive) {
  return std::make_unique<DBIter>(std::move(internal), std::move(keep_alive));
}

}  // namespace stratakv
