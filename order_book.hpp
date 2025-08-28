#pragma once
#include <vector>
#include <algorithm>
#include <shared_mutex>
#include <chrono>
#include <ranges>

struct PriceLevel {
    double price;
    double size;
};

// Order book side type
enum class Side { Bid, Ask };

// Thread-safe, dynamically-sized order book side (bid/ask)
template<Side S, size_t MaxLevels = 50>
class OrderBookSide {
public:
    static constexpr size_t MAX_LEVELS = MaxLevels;
    OrderBookSide() {
        levels_.reserve(MAX_LEVELS); // Pre-allocate to minimize dynamic allocations
    }
    OrderBookSide(const OrderBookSide& other) {
        std::shared_lock lock(other.mutex_);
        levels_ = other.levels_;
        levels_.reserve(MAX_LEVELS); // Ensure reserved after copy
    }
    OrderBookSide& operator=(const OrderBookSide& other) {
        if (this != &other) {
            std::unique_lock lock_this(mutex_, std::defer_lock);
            std::unique_lock lock_other(other.mutex_, std::defer_lock);
            std::lock(lock_this, lock_other);
            levels_ = other.levels_;
        }
        return *this;
    }
    OrderBookSide(OrderBookSide&& other) noexcept {
        std::unique_lock lock(other.mutex_);
        levels_ = std::move(other.levels_);
        levels_.reserve(MAX_LEVELS); // Ensure reserved after move
    }
    OrderBookSide& operator=(OrderBookSide&& other) noexcept {
        if (this != &other) {
            std::unique_lock lock_this(mutex_, std::defer_lock);
            std::unique_lock lock_other(other.mutex_, std::defer_lock);
            std::lock(lock_this, lock_other);
            levels_ = std::move(other.levels_);
        }
        return *this;
    }
    // Insert or update a price level, maintaining sorted order
    void upsert(double price, double size) {
        std::unique_lock lock(mutex_);
        auto comp = S == Side::Bid ?
            [](const PriceLevel& lvl, double p) { return lvl.price > p; } :
            [](const PriceLevel& lvl, double p) { return lvl.price < p; };
        auto it = std::lower_bound(levels_.begin(), levels_.end(), price, comp);
        if (it != levels_.end() && it->price == price) {
            it->size = size;
        } else {
            levels_.insert(it, {price, size});
        }
    }
    // Atomically update the side with new levels (replaces all)
    void update(const std::vector<PriceLevel>& new_levels) {
        std::unique_lock lock(mutex_);
        levels_ = new_levels;
        levels_.reserve(MAX_LEVELS); // Ensure reserved after update
        auto comp = S == Side::Bid ?
            [](const PriceLevel& a, const PriceLevel& b) { return a.price > b.price; } :
            [](const PriceLevel& a, const PriceLevel& b) { return a.price < b.price; };
        std::sort(levels_.begin(), levels_.end(), comp);
    }
    // Atomically get a snapshot
    std::vector<PriceLevel> snapshot() const {
        std::shared_lock lock(mutex_);
        return levels_;
    }
    // New: Get top N non-empty levels using std::ranges
    std::vector<PriceLevel> top_n_non_empty(size_t n) const {
        std::shared_lock lock(mutex_);
        auto filtered = levels_ | std::views::filter([](const PriceLevel& lvl){ return lvl.size > 0; })
                                | std::views::take(n);
        return std::vector<PriceLevel>(filtered.begin(), filtered.end());
    }
private:
    std::vector<PriceLevel> levels_;
    mutable std::shared_mutex mutex_;
};

// Aggregated order book (bid/ask)
class AggregatedOrderBook {
public:
    OrderBookSide<Side::Bid> bids;
    OrderBookSide<Side::Ask> asks;
    std::chrono::steady_clock::time_point timestamp; // For latency benchmarking
};
