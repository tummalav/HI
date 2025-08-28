/**
 * @file utils.hpp
 * @brief Utility functions for symbol normalization, price/size normalization, lot size handling, sanity checks, and logging.
 *
 * Configurable parameters (set in config.json):
 *   - price_decimals: Number of decimals for price normalization
 *   - size_decimals: Number of decimals for size normalization
 *   - lot_size: Minimum tradable size
 *   - outlier_threshold: Maximum allowed deviation from the median price (fraction, e.g., 0.1 for 10%)
 *   - min_size: Minimum allowed order size
 *   - max_size: Maximum allowed order size
 */

#pragma once
#include <string>
#include <cmath>
#include <algorithm>
#include <vector>
#include <cctype>
#include <limits>
#include <iostream>

/**
 * @brief Normalize a symbol to a canonical form (e.g., BTCUSDT).
 * Handles dashes, underscores, slashes, case, and common CEX quirks (XBT->BTC, BUSD->USDT, USD->USDT).
 * @param symbol The input symbol string.
 * @return Normalized symbol string.
 */
inline std::string normalize_symbol(const std::string& symbol) {
    // Enhanced symbol normalization: supports more CEX quirks and is case-insensitive
    std::string s;
    for (char c : symbol) {
        if (!std::isspace(c) && c != '-' && c != '_' && c != '/') s += std::toupper(c);
    }
    // Map XBT to BTC, USD to USDT, BUSD to USDT, etc.
    if (s.find("XBT") != std::string::npos) s.replace(s.find("XBT"), 3, "BTC");
    if (s.find("BUSD") != std::string::npos) s.replace(s.find("BUSD"), 4, "USDT");
    if (s.find("USD") != std::string::npos && s.find("USDT") == std::string::npos) s.replace(s.find("USD"), 3, "USDT");
    // Remove trailing or leading non-alphanum
    while (!s.empty() && !std::isalnum(s.front())) s.erase(s.begin());
    while (!s.empty() && !std::isalnum(s.back())) s.pop_back();
    return s;
}

/**
 * @brief Normalize a value to a given number of decimals.
 * @param value The value to normalize.
 * @param decimals Number of decimals.
 * @return Normalized value.
 */
inline double normalize_to_decimals(double value, int decimals) {
    double factor = std::pow(10.0, decimals);
    return std::round(value * factor) / factor;
}

/**
 * @brief Normalize price to a given number of decimals.
 * @param price The price value.
 * @param decimals Number of decimals (default 2).
 * @return Normalized price.
 */
inline double normalize_price(double price, int decimals = 2) {
    return normalize_to_decimals(price, decimals);
}

/**
 * @brief Normalize size to a given number of decimals.
 * @param size The size value.
 * @param decimals Number of decimals (default 6).
 * @return Normalized size.
 */
inline double normalize_size(double size, int decimals = 6) {
    return normalize_to_decimals(size, decimals);
}

/**
 * @brief Round size down to nearest lot size.
 * @param size The size value.
 * @param lot_size The lot size.
 * @return Rounded size.
 */
inline double round_lot(double size, double lot_size) {
    return std::floor(size / lot_size) * lot_size;
}

/**
 * @brief Round size up to nearest lot size.
 * @param size The size value.
 * @param lot_size The lot size.
 * @return Rounded size.
 */
inline double round_lot_ceil(double size, double lot_size) {
    return std::ceil(size / lot_size) * lot_size;
}

/**
 * @brief Check if a size is a valid multiple of the lot size.
 * @param size The size value.
 * @param lot_size The lot size.
 * @return True if valid, false otherwise.
 */
inline bool is_valid_lot(double size, double lot_size) {
    return std::fabs(std::fmod(size, lot_size)) < 1e-9;
}

/**
 * @brief Check if a value is NaN or Inf.
 * @param v The value.
 * @return True if NaN or Inf, false otherwise.
 */
inline bool is_nan_or_inf(double v) {
    return std::isnan(v) || !std::isfinite(v);
}

/**
 * @brief Check if a price is reasonable compared to a reference price.
 * @param price The price to check.
 * @param ref The reference price (e.g., median).
 * @param pct Allowed deviation (fraction, e.g., 0.1 for 10%).
 * @return True if reasonable, false otherwise.
 */
inline bool is_reasonable_price(double price, double ref, double pct = 0.1) {
    return price > 0 && !is_nan_or_inf(price) && ref > 0 && std::abs(price - ref) / ref < pct;
}

/**
 * @brief Check if a size is reasonable (within min/max bounds).
 * @param size The size to check.
 * @param min_sz Minimum allowed size.
 * @param max_sz Maximum allowed size.
 * @return True if reasonable, false otherwise.
 */
inline bool is_reasonable_size(double size, double min_sz = 1e-6, double max_sz = 1e3) {
    return size >= min_sz && size <= max_sz && !is_nan_or_inf(size);
}

/**
 * @brief Compute the median of a vector of prices.
 * @param prices Vector of price values.
 * @return Median price, or 0 if empty.
 */
inline double median_price(const std::vector<double>& prices) {
    if (prices.empty()) return 0;
    std::vector<double> sorted = prices;
    std::sort(sorted.begin(), sorted.end());
    size_t n = sorted.size();
    return n % 2 ? sorted[n/2] : 0.5 * (sorted[n/2-1] + sorted[n/2]);
}

/**
 * @brief Structured logging utility.
 * @param lvl Log level (INFO, WARN, ERROR).
 * @param msg Message to log.
 */
enum class LogLevel { INFO, WARN, ERROR };
inline void log(LogLevel lvl, const std::string& msg) {
    const char* lvl_str = lvl == LogLevel::INFO ? "[INFO]" : (lvl == LogLevel::WARN ? "[WARN]" : "[ERROR]");
    std::cout << lvl_str << " " << msg << std::endl;
}
