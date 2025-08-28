#include "aggregator.hpp"
#include "utils.hpp"
#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>

extern Metrics metrics;

Aggregator::Aggregator(std::vector<ConnectorVariant>&& cexs, const NormalizationConfig& normCfg)
    : cexs_(std::move(cexs)), normCfg_(normCfg) {}

Aggregator::~Aggregator() {
    stop();
}

void Aggregator::start() {
    running_ = true;
    // Register update callbacks for each CEX
    for (size_t i = 0; i < cexs_.size(); ++i) {
        std::visit([this, i](auto& cex) {
            cex.start([this, i](const AggregatedOrderBook& book) {
                on_cex_update(i, book);
            });
        }, cexs_[i]);
    }
    // Start merge thread
    merge_thread_ = std::thread([this]() {
        try {
            while (running_) {
                try {
                    merge_books();
                    if (cb_) cb_(merged_book_);
                } catch (const std::exception& e) {
                    std::cerr << "Exception in merge thread: " << e.what() << std::endl;
                } catch (...) {
                    std::cerr << "Unknown exception in merge thread." << std::endl;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
        } catch (const std::exception& e) {
            std::cerr << "Fatal exception in merge thread: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "Unknown fatal exception in merge thread." << std::endl;
        }
    });
}

void Aggregator::stop() {
    running_ = false;
    for (auto& cex : cexs_) std::visit([](auto& c){ c.stop(); }, cex);
    if (merge_thread_.joinable()) merge_thread_.join();
}

AggregatedOrderBook Aggregator::snapshot() const {
    std::shared_lock lock(books_mutex_);
    return merged_book_;
}

void Aggregator::register_callback(SnapshotCallback cb) {
    cb_ = std::move(cb);
}

void Aggregator::on_cex_update(size_t idx, const AggregatedOrderBook& book) {
    // Push update into the queue for the merge thread to process
    update_queue_.push({idx, book});
}

void Aggregator::merge_books() {
    // Drain the update queue and update books_ accordingly
    std::pair<size_t, AggregatedOrderBook> update;
    while (update_queue_.try_pop(update)) {
        std::unique_lock lock(books_mutex_);
        books_[update.first] = update.second;
        last_update_[update.first] = std::chrono::steady_clock::now();
    }
    using namespace std;
    constexpr auto STALE_THRESHOLD = chrono::milliseconds(STALE_MS);
    auto now = chrono::steady_clock::now();
    map<double, double, greater<>> bid_map;
    map<double, double, less<>> ask_map;
    int active_sources = 0;
    vector<double> all_prices;
    for (size_t src = 0; src < books_.size(); ++src) {
        if (now - last_update_[src] > STALE_THRESHOLD) {
            log(LogLevel::WARN, "Source " + std::to_string(src) + " is stale. Ignoring its data.");
            metrics.staleness_events++;
            continue;
        }
        // TODO: Check for paused/suspended market flag in connector and skip if paused
        ++active_sources;
        const auto& book = books_[src];
        auto bids = book.bids.snapshot();
        auto asks = book.asks.snapshot();
        for (const auto& lvl : bids) {
            double price = normalize_price(lvl.price, normCfg_.price_decimals);
            double size = round_lot(normalize_size(lvl.size, normCfg_.size_decimals), normCfg_.lot_size);
            if (is_reasonable_price(price, 25000, normCfg_.outlier_threshold) && is_reasonable_size(size, normCfg_.min_size, normCfg_.max_size)) {
                bid_map[price] += size;
                all_prices.push_back(price);
            }
        }
        for (const auto& lvl : asks) {
            double price = normalize_price(lvl.price, normCfg_.price_decimals);
            double size = round_lot(normalize_size(lvl.size, normCfg_.size_decimals), normCfg_.lot_size);
            if (is_reasonable_price(price, 25000, normCfg_.outlier_threshold) && is_reasonable_size(size, normCfg_.min_size, normCfg_.max_size)) {
                ask_map[price] += size;
                all_prices.push_back(price);
            }
        }
    }
    // Outlier filtering: remove prices outside threshold of median
    double med = median_price(all_prices);
    auto filter_map = [&](auto& m) {
        for (auto it = m.begin(); it != m.end(); ) {
            if (!is_reasonable_price(it->first, med, normCfg_.outlier_threshold)) it = m.erase(it);
            else ++it;
        }
    };
    filter_map(bid_map);
    filter_map(ask_map);
    vector<PriceLevel> merged_bids, merged_asks;
    merged_bids.reserve(OrderBookSide::MAX_LEVELS);
    merged_asks.reserve(OrderBookSide::MAX_LEVELS);
    for (const auto& [price, size] : bid_map) {
        if (merged_bids.size() >= OrderBookSide::MAX_LEVELS) break;
        merged_bids.push_back({price, size});
    }
    for (const auto& [price, size] : ask_map) {
        if (merged_asks.size() >= OrderBookSide::MAX_LEVELS) break;
        merged_asks.push_back({price, size});
    }
    double best_bid = merged_bids.empty() ? 0 : merged_bids[0].price;
    double best_ask = merged_asks.empty() ? 1e9 : merged_asks[0].price;
    if (best_bid == 0 || best_ask == 1e9 || best_bid > best_ask) {
        merged_bids.clear();
        merged_asks.clear();
        log(LogLevel::WARN, "Book is empty or crossed. Not publishing.");
    } else {
        log(LogLevel::INFO, "Aggregated book: active_sources=" + std::to_string(active_sources) + ", best_bid=" + std::to_string(best_bid) + ", best_ask=" + std::to_string(best_ask));
    }
    merged_book_.bids.update(merged_bids);
    merged_book_.asks.update(merged_asks);
}
