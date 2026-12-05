#include "db/merging_iterator.h"

#include <gtest/gtest.h>

#include <map>
#include <random>

#include "test_util.h"

namespace stratakv {
namespace {

// Fuente en memoria para alimentar al iterador de mezcla.
class VectorIterator final : public InternalIterator {
 public:
  struct Item {
    std::string key;
    ValueType type;
    std::string value;
  };
  explicit VectorIterator(std::vector<Item> items) : items_(std::move(items)) {}

  [[nodiscard]] bool Valid() const override { return pos_ < items_.size(); }
  void SeekToFirst() override { pos_ = 0; }
  void Seek(std::string_view target) override {
    pos_ = 0;
    while (pos_ < items_.size() && items_[pos_].key < target) ++pos_;
  }
  void Next() override { ++pos_; }
  [[nodiscard]] std::string_view key() const override { return items_[pos_].key; }
  [[nodiscard]] ValueType type() const override { return items_[pos_].type; }
  [[nodiscard]] std::string_view value() const override { return items_[pos_].value; }
  [[nodiscard]] Status status() const override { return Status::Ok(); }

 private:
  std::vector<Item> items_;
  std::size_t pos_ = 0;
};

using V = ValueType;

TEST(MergingIterator, LaFuenteMasNuevaGanaLosEmpates) {
  std::vector<std::unique_ptr<InternalIterator>> children;
  children.push_back(std::make_unique<VectorIterator>(
      std::vector<VectorIterator::Item>{{"b", V::kDeletion, ""}, {"d", V::kValue, "d-nuevo"}}));
  children.push_back(std::make_unique<VectorIterator>(std::vector<VectorIterator::Item>{
      {"a", V::kValue, "a"}, {"b", V::kValue, "b-viejo"}, {"d", V::kValue, "d-viejo"}}));
  auto it = NewMergingIterator(std::move(children));

  std::string seen;
  for (it->SeekToFirst(); it->Valid(); it->Next()) {
    seen += std::string(it->key()) +
            (it->type() == V::kDeletion ? "(x)" : "=" + std::string(it->value())) + " ";
  }
  EXPECT_EQ(seen, "a=a b(x) d=d-nuevo ");
}

TEST(MergingIterator, SinFuentesOVacias) {
  auto none = NewMergingIterator({});
  none->SeekToFirst();
  EXPECT_FALSE(none->Valid());

  std::vector<std::unique_ptr<InternalIterator>> children;
  children.push_back(std::make_unique<VectorIterator>(std::vector<VectorIterator::Item>{}));
  children.push_back(std::make_unique<EmptyIterator>());
  auto it = NewMergingIterator(std::move(children));
  it->SeekToFirst();
  EXPECT_FALSE(it->Valid());
}

TEST(MergingIterator, PropagaErrores) {
  std::vector<std::unique_ptr<InternalIterator>> children;
  children.push_back(std::make_unique<EmptyIterator>(Status::Corruption("x")));
  auto it = NewMergingIterator(std::move(children));
  it->SeekToFirst();
  EXPECT_TRUE(it->status().IsCorruption());
}

TEST(MergingIterator, ContraModeloConMuchasFuentes) {
  std::mt19937_64 rng(11);
  constexpr int kSources = 12;
  std::map<std::string, std::string> model;  // resultado esperado: gana la más nueva
  std::vector<std::map<std::string, std::string>> sources(kSources);
  for (int s = 0; s < kSources; ++s) {
    for (int i = 0; i < 300; ++i) {
      sources[static_cast<std::size_t>(s)][test::Key(rng() % 2000)] =
          "s" + std::to_string(s) + "-" + std::to_string(i);
    }
  }
  for (int s = kSources - 1; s >= 0; --s) {
    for (const auto& [k, v] : sources[static_cast<std::size_t>(s)]) model[k] = v;
  }

  std::vector<std::unique_ptr<InternalIterator>> children;
  for (const auto& src : sources) {
    std::vector<VectorIterator::Item> items;
    for (const auto& [k, v] : src) items.push_back({k, V::kValue, v});
    children.push_back(std::make_unique<VectorIterator>(std::move(items)));
  }
  auto it = NewMergingIterator(std::move(children));
  it->SeekToFirst();
  for (const auto& [k, v] : model) {
    ASSERT_TRUE(it->Valid());
    ASSERT_EQ(it->key(), k);
    EXPECT_EQ(it->value(), v);
    it->Next();
  }
  EXPECT_FALSE(it->Valid());

  it->Seek(test::Key(1000));
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key(), model.lower_bound(test::Key(1000))->first);
}

}  // namespace
}  // namespace stratakv
