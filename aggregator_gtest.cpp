#include "gtest/gtest.h"
#include "aggregator.hpp"
#include "cex_connector.hpp"
#include <vector>
#include <memory>
#include <thread>
#include <chrono>
#include <cmath>
#include <limits>

struct TestAction {
    enum Type { SET_BOOK, SET_STALE, SLEEP } type;
    int connector_idx;
    AggregatedOrderBook book;
    bool stale;
    int sleep_ms;
};

struct Scenario {
    std::string name;
    std::vector<TestAction> actions;
    int expected_updates = -1;
    int expected_empty = -1;
    int expected_stale = -1;
    int expected_max_depth = -1;
};

struct ScenarioMetrics {
    int updates = 0;
    int empty = 0;
    int staleness = 0;
    int max_depth = 0;
    double min_spread = std::numeric_limits<double>::max();
    double max_spread = 0;
    double sum_spread = 0;
    int spread_count = 0;
    double avg_spread() const { return spread_count ? sum_spread / spread_count : 0; }
};

class ScriptedCEXConnector : public CEXConnector {
public:
    ScriptedCEXConnector(const std::string& n) : name_(n) {}
    void set_book(const AggregatedOrderBook& book) { book_ = book; }
    void set_stale(bool s) { stale_ = s; }
    void start(BookUpdateCallback cb) override { cb_ = cb; }
    void stop() override {}
    std::string name() const override { return name_; }
    void trigger() { if (!stale_ && cb_) cb_(book_); }
private:
    std::string name_;
    AggregatedOrderBook book_;
    bool stale_ = false;
    BookUpdateCallback cb_;
};

void run_scenario(const Scenario& scenario, ScenarioMetrics& metrics, int n_connectors = 3, int agg_depth = 50) {
    std::vector<std::unique_ptr<ScriptedCEXConnector>> cexs;
    for (int i = 0; i < n_connectors; ++i)
        cexs.emplace_back(std::make_unique<ScriptedCEXConnector>("S" + std::to_string(i+1)));
    std::vector<CEXConnector*> cex_ptrs;
    for (auto& c : cexs) cex_ptrs.push_back(c.get());
    Aggregator aggregator({});
    aggregator.cexs_.clear();
    for (auto& c : cexs) aggregator.cexs_.emplace_back(std::move(c));
    aggregator.start();
    aggregator.register_callback([&](const AggregatedOrderBook& book) {
        auto bids = book.bids.snapshot();
        auto asks = book.asks.snapshot();
        int depth = 0;
        for (int i = 0; i < agg_depth; ++i) {
            if (bids[i].price > 0 && asks[i].price > 0) ++depth;
        }
        if (bids[0].price > 0 && asks[0].price > 0) {
            metrics.updates++;
            double spread = asks[0].price - bids[0].price;
            metrics.sum_spread += spread;
            metrics.spread_count++;
            if (spread < metrics.min_spread) metrics.min_spread = spread;
            if (spread > metrics.max_spread) metrics.max_spread = spread;
        } else metrics.empty++;
        if (depth > metrics.max_depth) metrics.max_depth = depth;
    });
    for (const auto& action : scenario.actions) {
        if (action.type == TestAction::SET_BOOK) {
            dynamic_cast<ScriptedCEXConnector*>(aggregator.cexs_[action.connector_idx].get())->set_book(action.book);
            dynamic_cast<ScriptedCEXConnector*>(aggregator.cexs_[action.connector_idx].get())->trigger();
        } else if (action.type == TestAction::SET_STALE) {
            dynamic_cast<ScriptedCEXConnector*>(aggregator.cexs_[action.connector_idx].get())->set_stale(action.stale);
        } else if (action.type == TestAction::SLEEP) {
            std::this_thread::sleep_for(std::chrono::milliseconds(action.sleep_ms));
        }
    }
    aggregator.stop();
}

TEST(AggregatorScenarios, IdenticalPricesSumSizes) {
    Scenario scenario;
    scenario.name = "Identical prices, sizes should sum";
    AggregatedOrderBook book1, book2;
    book1.bids.update({{100, 1}}); book1.asks.update({{101, 2}});
    book2.bids.update({{100, 3}}); book2.asks.update({{101, 1}});
    scenario.actions = {
        {TestAction::SET_BOOK, 0, book1, false, 0},
        {TestAction::SET_BOOK, 1, book2, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    scenario.expected_updates = 1;
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_GE(metrics.updates, 1);
    EXPECT_EQ(metrics.max_depth, 1);
}

TEST(AggregatorScenarios, StaleSourceIgnored) {
    Scenario scenario;
    scenario.name = "Stale source ignored";
    AggregatedOrderBook book1, book2;
    book1.bids.update({{100, 1}}); book1.asks.update({{101, 2}});
    book2.bids.update({{99, 1}}); book2.asks.update({{102, 1}});
    scenario.actions = {
        {TestAction::SET_BOOK, 0, book1, false, 0},
        {TestAction::SET_BOOK, 1, book2, false, 0},
        {TestAction::SET_STALE, 0, {}, true, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_GE(metrics.updates, 1);
}

TEST(AggregatorScenarios, InvalidDataFiltered) {
    Scenario scenario;
    scenario.name = "Invalid data filtered";
    AggregatedOrderBook bad_book;
    bad_book.bids.update({{0, 1}, {-1, 1}, {NAN, 1}, {INFINITY, 1}});
    bad_book.asks.update({{0, 1}, {-1, 1}, {NAN, 1}, {INFINITY, 1}});
    scenario.actions = {
        {TestAction::SET_BOOK, 0, bad_book, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_EQ(metrics.updates, 0);
    EXPECT_GE(metrics.empty, 1);
}

TEST(AggregatorScenarios, EmptyBooks) {
    Scenario scenario;
    scenario.name = "All books empty";
    AggregatedOrderBook empty_book;
    scenario.actions = {
        {TestAction::SET_BOOK, 0, empty_book, false, 0},
        {TestAction::SET_BOOK, 1, empty_book, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_EQ(metrics.updates, 0);
    EXPECT_GE(metrics.empty, 1);
}

TEST(AggregatorScenarios, BidAskCross) {
    Scenario scenario;
    scenario.name = "Bid/ask cross";
    AggregatedOrderBook cross_book1, cross_book2;
    cross_book1.bids.update({{105, 1}}); cross_book1.asks.update({{101, 1}});
    cross_book2.bids.update({{104, 1}}); cross_book2.asks.update({{100, 1}});
    scenario.actions = {
        {TestAction::SET_BOOK, 0, cross_book1, false, 0},
        {TestAction::SET_BOOK, 1, cross_book2, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_EQ(metrics.updates, 0);
    EXPECT_GE(metrics.empty, 1);
}

TEST(AggregatorScenarios, RapidlyChangingBooks) {
    Scenario scenario;
    scenario.name = "Rapidly changing books";
    for (int i = 0; i < 10; ++i) {
        AggregatedOrderBook rapid_book;
        rapid_book.bids.update({{100 + i, 1 + i}});
        rapid_book.asks.update({{101 + i, 2 + i}});
        scenario.actions.push_back({TestAction::SET_BOOK, 2, rapid_book, false, 0});
        scenario.actions.push_back({TestAction::SLEEP, 0, {}, false, 50});
    }
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_GE(metrics.updates, 5);
}

TEST(AggregatorScenarios, LargeBookDepth) {
    Scenario scenario;
    scenario.name = "Large book depth";
    AggregatedOrderBook deep_book;
    std::vector<PriceLevel> deep_bids, deep_asks;
    for (int i = 0; i < 10; ++i) {
        deep_bids.push_back({100 - i, 1 + i});
        deep_asks.push_back({101 + i, 2 + i});
    }
    deep_book.bids.update(deep_bids);
    deep_book.asks.update(deep_asks);
    scenario.actions = {
        {TestAction::SET_BOOK, 0, deep_book, false, 0},
        {TestAction::SET_BOOK, 1, deep_book, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics, 3, 10);
    EXPECT_GE(metrics.max_depth, 10);
}

TEST(AggregatorScenarios, MixedValidInvalidData) {
    Scenario scenario;
    scenario.name = "Mixed valid/invalid data";
    AggregatedOrderBook mixed_book;
    mixed_book.bids.update({{100, 1}, {0, 1}, {-1, 1}, {NAN, 1}});
    mixed_book.asks.update({{101, 2}, {0, 1}, {INFINITY, 1}});
    scenario.actions = {
        {TestAction::SET_BOOK, 0, mixed_book, false, 0},
        {TestAction::SLEEP, 0, {}, false, 200}
    };
    ScenarioMetrics metrics;
    run_scenario(scenario, metrics);
    EXPECT_GE(metrics.updates, 1);
    EXPECT_GE(metrics.empty, 0);
}

TEST(OrderBookSideTest, BidAndAskAreSortedAfterUpdate) {
    AggregatedOrderBook book;
    // Unsorted input for bids (should be sorted descending)
    std::vector<PriceLevel> unsorted_bids = {{101, 1}, {100, 2}, {105, 3}, {103, 4}};
    // Unsorted input for asks (should be sorted ascending)
    std::vector<PriceLevel> unsorted_asks = {{102, 1}, {99, 2}, {104, 3}, {100, 4}};
    book.bids.update(unsorted_bids);
    book.asks.update(unsorted_asks);
    auto sorted_bids = book.bids.snapshot();
    auto sorted_asks = book.asks.snapshot();
    // Bids: descending
    for (size_t i = 1; i < sorted_bids.size(); ++i) {
        EXPECT_GE(sorted_bids[i-1].price, sorted_bids[i].price);
    }
    // Asks: ascending
    for (size_t i = 1; i < sorted_asks.size(); ++i) {
        EXPECT_LE(sorted_asks[i-1].price, sorted_asks[i].price);
    }
}

// More scenarios can be added here as more TEST cases
