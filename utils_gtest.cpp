#include <gtest/gtest.h>
#include <vector>
#include <cmath>
#include <limits>

// Simulate the proto PriceLevel for local tests
struct PriceLevel {
    double price;
    double size;
};

// --- Analytics Functions (matching bbo_client.cpp logic) ---

double computeVolumeBand(const std::vector<PriceLevel>& levels, double target_volume) {
    double cum_vol = 0;
    double price = 0;
    for (const auto& lvl : levels) {
        cum_vol += lvl.size;
        price = lvl.price;
        if (cum_vol >= target_volume) return price;
    }
    return 0;
}

std::pair<double, double> computeBBO(const std::vector<PriceLevel>& bids, const std::vector<PriceLevel>& asks) {
    if (!bids.empty() && !asks.empty()) {
        return {bids[0].price, asks[0].price};
    }
    return {0, 0};
}

std::pair<double, double> computePriceBand(double bbo, double bps) {
    double lower = bbo * (1 - bps / 10000.0);
    double upper = bbo * (1 + bps / 10000.0);
    return {lower, upper};
}

// --- Tests ---

TEST(BBOAnalyticsTest, ComputeBBO) {
    std::vector<PriceLevel> bids = {{105, 1}, {104, 2}};
    std::vector<PriceLevel> asks = {{106, 1}, {107, 2}};
    auto [bid, ask] = computeBBO(bids, asks);
    EXPECT_EQ(bid, 105);
    EXPECT_EQ(ask, 106);
}

TEST(BBOAnalyticsTest, ComputeVolumeBand) {
    std::vector<PriceLevel> bids = {{105, 1}, {104, 2}, {103, 3}};
    double band1 = computeVolumeBand(bids, 2); // Should reach at price 104
    double band2 = computeVolumeBand(bids, 6); // Should reach at price 103
    double band3 = computeVolumeBand(bids, 10); // Not enough volume, should be 0
    EXPECT_EQ(band1, 104);
    EXPECT_EQ(band2, 103);
    EXPECT_EQ(band3, 0);
}

TEST(BBOAnalyticsTest, ComputePriceBand) {
    double bbo = 100;
    auto [lower, upper] = computePriceBand(bbo, 100); // 100bps = 1%
    EXPECT_DOUBLE_EQ(lower, 99);
    EXPECT_DOUBLE_EQ(upper, 101);
}

TEST(BBOAnalyticsTest, EmptyBooks) {
    std::vector<PriceLevel> bids, asks;
    auto [bid, ask] = computeBBO(bids, asks);
    EXPECT_EQ(bid, 0);
    EXPECT_EQ(ask, 0);
    double band = computeVolumeBand(bids, 1);
    EXPECT_EQ(band, 0);
}

TEST(BBOAnalyticsTest, CrossedBookWarning) {
    std::vector<PriceLevel> bids = {{110, 1}};
    std::vector<PriceLevel> asks = {{109, 1}};
    auto [bid, ask] = computeBBO(bids, asks);
    EXPECT_GT(bid, ask);
}

// Add more edge case tests as needed

