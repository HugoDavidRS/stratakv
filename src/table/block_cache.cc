#include "table/block_cache.h"

namespace stratakv {

BlockCache::BlockCache(std::size_t capacity_bytes) {
  for (auto& shard : shards_) shard.capacity = (capacity_bytes + kShards - 1) / kShards;
}

std::shared_ptr<const Block> BlockCache::Lookup(const Key& key) {
  Shard& shard = ShardFor(key);
  std::lock_guard lock(shard.mu);
  auto it = shard.map.find(key);
  if (it == shard.map.end()) {
    misses_.fetch_add(1, std::memory_order_relaxed);
    return nullptr;
  }
  shard.lru.splice(shard.lru.begin(), shard.lru, it->second);
  hits_.fetch_add(1, std::memory_order_relaxed);
  return it->second->second;
}

void BlockCache::Insert(const Key& key, std::shared_ptr<const Block> block) {
  Shard& shard = ShardFor(key);
  const std::size_t charge = block->size();
  if (charge > shard.capacity) return;  // no cabe: no tiene sentido expulsar todo
  std::lock_guard lock(shard.mu);
  if (auto it = shard.map.find(key); it != shard.map.end()) {
    shard.usage -= it->second->second->size();
    shard.lru.erase(it->second);
    shard.map.erase(it);
  }
  shard.lru.emplace_front(key, std::move(block));
  shard.map[key] = shard.lru.begin();
  shard.usage += charge;
  while (shard.usage > shard.capacity && !shard.lru.empty()) {
    auto& victim = shard.lru.back();
    shard.usage -= victim.second->size();
    shard.map.erase(victim.first);
    shard.lru.pop_back();
  }
}

void BlockCache::EraseFile(std::uint64_t file_number) {
  for (auto& shard : shards_) {
    std::lock_guard lock(shard.mu);
    for (auto it = shard.lru.begin(); it != shard.lru.end();) {
      if (it->first.file_number == file_number) {
        shard.usage -= it->second->size();
        shard.map.erase(it->first);
        it = shard.lru.erase(it);
      } else {
        ++it;
      }
    }
  }
}

std::size_t BlockCache::usage() const {
  std::size_t total = 0;
  for (auto& shard : shards_) {
    std::lock_guard lock(shard.mu);
    total += shard.usage;
  }
  return total;
}

}  // namespace stratakv
