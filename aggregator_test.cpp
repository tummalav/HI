#include "aggregator.hpp"
#include "cex_connector.hpp"
#include <iostream>
#include <thread>
#include <vector>
#include <memory>
#include <chrono>
#include <atomic>
#include <cstdlib>

// Custom mock connector for test scenarios
class TestCEXConnector : public CEXConnector {
public:
    TestCEXConnector(const std::string& n) : name_(n) {}
    void set_book(const AggregatedOrderBook& book) {
        book_ = book;
    }
    void set_stale(bool s) { stale_ = s; }
    void start(BookUpdateCallback cb) override {
        running_ = true;
        worker_ = std::thread([this, cb]() {
            while (running_) {
                if (!stale_) cb(book_);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
    }
    void stop() override {
        running_ = false;
        if (worker_.joinable()) worker_.join();
    }
    std::string name() const override { return name_; }
private:
    std::string name_;
    AggregatedOrderBook book_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stale_{false};
    std::thread worker_;
};

struct Metrics {
    std::atomic<int> updates{0};
    std::atomic<int> empty_or_crossed{0};
    std::atomic<int> staleness_events{0};
    std::atomic<int> max_depth{0};
} metrics;

int STALE_MS = 1000;
int AGG_DEPTH = 50;

void print_metrics() {
    std::cout << "\n--- Metrics ---\n";
    std::cout << "Updates published: " << metrics.updates << std::endl;
    std::cout << "Empty/crossed books: " << metrics.empty_or_crossed << std::endl;
    std::cout << "Staleness events: " << metrics.staleness_events << std::endl;
    std::cout << "Max book depth: " << metrics.max_depth << std::endl;
}

void print_book(const AggregatedOrderBook& book) {
    auto bids = book.bids.snapshot();
    auto asks = book.asks.snapshot();
    int depth = 0;
    for (int i = 0; i < AGG_DEPTH; ++i) {
        if (bids[i].price > 0 && asks[i].price > 0) ++depth;
    }
    if (depth > metrics.max_depth) metrics.max_depth = depth;
    if (bids[0].price > 0 && asks[0].price > 0) {
        std::cout << "Merged BBO: bid=" << bids[0].price << "@" << bids[0].size << ", ask=" << asks[0].price << "@" << asks[0].size << std::endl;
        metrics.updates++;
    } else {
        std::cout << "Merged BBO: EMPTY" << std::endl;
        metrics.empty_or_crossed++;
    }
}

int main() {
    // Config from env or default
    if (const char* env = std::getenv("STALE_MS")) STALE_MS = std::atoi(env);
    if (const char* env = std::getenv("AGG_DEPTH")) AGG_DEPTH = std::atoi(env);
    // Create 3 test connectors
    std::vector<std::unique_ptr<CEXConnector>> cexs;
    for (int i = 0; i < 3; ++i)
        cexs.emplace_back(std::make_unique<TestCEXConnector>("T" + std::to_string(i+1)));
    Aggregator aggregator(std::move(cexs));
    aggregator.start();
    aggregator.register_callback(print_book);
    // Scenario 1: Normal books, identical prices
    AggregatedOrderBook book1, book2, book3;
    book1.bids.update({{100, 1}}); book1.asks.update({{101, 2}});
    book2.bids.update({{100, 3}}); book2.asks.update({{101, 1}});
    book3.bids.update({{99, 1}});  book3.asks.update({{102, 1}});
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[0].get())->set_book(book1);
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[1].get())->set_book(book2);
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[2].get())->set_book(book3);
    std::cout << "\n--- Scenario 1: Identical prices, sizes should sum ---\n";
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 2: One source goes stale
    std::cout << "\n--- Scenario 2: Source 1 goes stale ---\n";
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[0].get())->set_stale(true);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 3: Invalid data
    std::cout << "\n--- Scenario 3: Invalid data (negative/zero/NaN/Inf) ---\n";
    AggregatedOrderBook bad_book;
    bad_book.bids.update({{0, 1}, {-1, 1}, {NAN, 1}, {INFINITY, 1}});
    bad_book.asks.update({{0, 1}, {-1, 1}, {NAN, 1}, {INFINITY, 1}});
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[1].get())->set_book(bad_book);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 4: Empty books
    std::cout << "\n--- Scenario 4: All books empty ---\n";
    AggregatedOrderBook empty_book;
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[0].get())->set_book(empty_book);
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[1].get())->set_book(empty_book);
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[2].get())->set_book(empty_book);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 5: Bid/ask cross
    std::cout << "\n--- Scenario 5: Bid/ask cross ---\n";
    AggregatedOrderBook cross_book1, cross_book2;
    cross_book1.bids.update({{105, 1}}); cross_book1.asks.update({{101, 1}});
    cross_book2.bids.update({{104, 1}}); cross_book2.asks.update({{100, 1}});
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[0].get())->set_book(cross_book1);
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[1].get())->set_book(cross_book2);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 6: Rapidly changing books
    std::cout << "\n--- Scenario 6: Rapidly changing books ---\n";
    for (int i = 0; i < 10; ++i) {
        AggregatedOrderBook rapid_book;
        rapid_book.bids.update({{100 + i, 1 + i}});
        rapid_book.asks.update({{101 + i, 2 + i}});
        dynamic_cast<TestCEXConnector*>(aggregator.cexs_[2].get())->set_book(rapid_book);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    // Scenario 7: All sources stale
    std::cout << "\n--- Scenario 7: All sources stale ---\n";
    for (int i = 0; i < 3; ++i)
        dynamic_cast<TestCEXConnector*>(aggregator.cexs_[i].get())->set_stale(true);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 8: Large book depth ---\n";
    std::cout << "\n--- Scenario 8: Large book depth ---\n";
    AggregatedOrderBook deep_book;
    std::vector<PriceLevel> deep_bids, deep_asks;
    for (int i = 0; i < AGG_DEPTH; ++i) {
        deep_bids.push_back({100 - i, 1 + i});
        deep_asks.push_back({101 + i, 2 + i});
    }
    deep_book.bids.update(deep_bids);
    deep_book.asks.update(deep_asks);
    for (int i = 0; i < 3; ++i) {
        dynamic_cast<TestCEXConnector*>(aggregator.cexs_[i].get())->set_stale(false);
        dynamic_cast<TestCEXConnector*>(aggregator.cexs_[i].get())->set_book(deep_book);
    }
    std::this_thread::sleep_for(std::chrono::seconds(2));
    // Scenario 9: Mixed valid/invalid data
    std::cout << "\n--- Scenario 9: Mixed valid/invalid data ---\n";
    AggregatedOrderBook mixed_book;
    mixed_book.bids.update({{100, 1}, {0, 1}, {-1, 1}, {NAN, 1}});
    mixed_book.asks.update({{101, 2}, {0, 1}, {INFINITY, 1}});
    dynamic_cast<TestCEXConnector*>(aggregator.cexs_[0].get())->set_book(mixed_book);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    aggregator.stop();
    print_metrics();
    return 0;
}
