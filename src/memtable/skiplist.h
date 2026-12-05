#pragma once

// Skiplist concurrente de un escritor y muchos lectores.
//
// - Las inserciones las hace un solo hilo a la vez (la base las serializa).
// - Los lectores no toman ningún candado: los punteros "siguiente" son
//   atómicos y se publican con release, así que un lector ve el nodo nuevo
//   completo o no lo ve.
// - Los nodos nunca se borran mientras viva la skiplist; la memoria es de una
//   Arena y se libera junto con la memtable.

#include <atomic>
#include <cassert>
#include <cstdint>
#include <random>

#include "util/arena.h"

namespace stratakv {

template <typename Key, class Comparator>
class SkipList {
 private:
  struct Node;

 public:
  SkipList(Comparator cmp, Arena* arena);
  SkipList(const SkipList&) = delete;
  SkipList& operator=(const SkipList&) = delete;

  // Requiere que no exista una clave igual.
  void Insert(const Key& key);
  [[nodiscard]] bool Contains(const Key& key) const;

  class Iterator {
   public:
    explicit Iterator(const SkipList* list) : list_(list) {}
    [[nodiscard]] bool Valid() const { return node_ != nullptr; }
    [[nodiscard]] const Key& key() const {
      assert(Valid());
      return node_->key;
    }
    void Next() {
      assert(Valid());
      node_ = node_->Next(0);
    }
    void Seek(const Key& target) { node_ = list_->FindGreaterOrEqual(target, nullptr); }
    void SeekToFirst() { node_ = list_->head_->Next(0); }

   private:
    const SkipList* list_;
    Node* node_ = nullptr;
  };

 private:
  static constexpr int kMaxHeight = 12;

  struct Node {
    explicit Node(const Key& k) : key(k) {}
    Key const key;

    Node* Next(int level) { return next[level].load(std::memory_order_acquire); }
    void SetNext(int level, Node* x) { next[level].store(x, std::memory_order_release); }
    Node* NoBarrierNext(int level) { return next[level].load(std::memory_order_relaxed); }
    void NoBarrierSetNext(int level, Node* x) { next[level].store(x, std::memory_order_relaxed); }

    // Arreglo de largo variable: el nodo se reserva con espacio para `height`.
    std::atomic<Node*> next[1];
  };

  Node* NewNode(const Key& key, int height);
  int RandomHeight();
  [[nodiscard]] int MaxHeight() const { return max_height_.load(std::memory_order_relaxed); }
  [[nodiscard]] bool Equal(const Key& a, const Key& b) const { return compare_(a, b) == 0; }
  [[nodiscard]] bool KeyIsAfterNode(const Key& key, Node* n) const {
    return n != nullptr && compare_(n->key, key) < 0;
  }
  Node* FindGreaterOrEqual(const Key& key, Node** prev) const;

  Comparator const compare_;
  Arena* const arena_;
  Node* const head_;
  std::atomic<int> max_height_{1};
  std::minstd_rand rnd_{0xdeadbeef};
};

template <typename Key, class Comparator>
typename SkipList<Key, Comparator>::Node* SkipList<Key, Comparator>::NewNode(const Key& key,
                                                                             int height) {
  char* mem = arena_->AllocateAligned(sizeof(Node) + sizeof(std::atomic<Node*>) *
                                                         static_cast<std::size_t>(height - 1));
  return new (mem) Node(key);
}

template <typename Key, class Comparator>
int SkipList<Key, Comparator>::RandomHeight() {
  // Probabilidad 1/4 de subir cada nivel.
  int height = 1;
  while (height < kMaxHeight && (rnd_() % 4) == 0) ++height;
  return height;
}

template <typename Key, class Comparator>
typename SkipList<Key, Comparator>::Node* SkipList<Key, Comparator>::FindGreaterOrEqual(
    const Key& key, Node** prev) const {
  Node* x = head_;
  int level = MaxHeight() - 1;
  while (true) {
    Node* next = x->Next(level);
    if (KeyIsAfterNode(key, next)) {
      x = next;
    } else {
      if (prev != nullptr) prev[level] = x;
      if (level == 0) return next;
      --level;
    }
  }
}

template <typename Key, class Comparator>
SkipList<Key, Comparator>::SkipList(Comparator cmp, Arena* arena)
    : compare_(cmp), arena_(arena), head_(NewNode(Key{}, kMaxHeight)) {
  for (int i = 0; i < kMaxHeight; ++i) head_->SetNext(i, nullptr);
}

template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Insert(const Key& key) {
  Node* prev[kMaxHeight];
  Node* x = FindGreaterOrEqual(key, prev);
  assert(x == nullptr || !Equal(key, x->key));
  (void)x;

  const int height = RandomHeight();
  if (height > MaxHeight()) {
    for (int i = MaxHeight(); i < height; ++i) prev[i] = head_;
    // Un lector que vea la altura nueva antes que los punteros nuevos solo
    // encuentra nullptr en esos niveles desde head_, lo cual es correcto.
    max_height_.store(height, std::memory_order_relaxed);
  }

  x = NewNode(key, height);
  for (int i = 0; i < height; ++i) {
    x->NoBarrierSetNext(i, prev[i]->NoBarrierNext(i));
    prev[i]->SetNext(i, x);  // publicación: release
  }
}

template <typename Key, class Comparator>
bool SkipList<Key, Comparator>::Contains(const Key& key) const {
  Node* x = FindGreaterOrEqual(key, nullptr);
  return x != nullptr && Equal(key, x->key);
}

}  // namespace stratakv
