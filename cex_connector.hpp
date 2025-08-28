#pragma once
#include "order_book.hpp"
#include <string>
#include <functional>
#include <thread>
#include <atomic>
#include <cmath>
#include <iostream>
#include <iomanip>

// CRTP base for CEX connectors
// Usage: class MyConnector : public CEXConnectorBase<MyConnector>
template <typename Derived>
class CEXConnectorBase {
public:
    using BookUpdateCallback = std::function<void(const AggregatedOrderBook&)>;
    void start(BookUpdateCallback cb) { static_cast<Derived*>(this)->start_impl(cb); }
    void stop() { static_cast<Derived*>(this)->stop_impl(); }
    std::string name() const { return static_cast<const Derived*>(this)->name_impl(); }
};

// Mock implementation for testing (replace with real WebSocket/REST later)
class MockCEXConnector : public CEXConnectorBase<MockCEXConnector> {
public:
    explicit MockCEXConnector(const std::string& n);
    void start_impl(BookUpdateCallback cb);
    void stop_impl();
    std::string name_impl() const { return name_; }
private:
    std::string name_;
    std::atomic<bool> running_{false};
    std::thread worker_;
};

// REST implementation for CEX market data
class RestCEXConnector : public CEXConnectorBase<RestCEXConnector> {
public:
    explicit RestCEXConnector(const std::string& name, const std::string& rest_url, int poll_interval_ms = 1000);
    void start_impl(BookUpdateCallback cb);
    void stop_impl();
    std::string name_impl() const { return name_; }
private:
    std::string name_;
    std::string rest_url_;
    int poll_interval_ms_;
    std::atomic<bool> running_{false};
    std::thread worker_;
};

// WebSocket implementation for CEX market data
class WssCEXConnector : public CEXConnectorBase<WssCEXConnector> {
public:
    explicit WssCEXConnector(const std::string& name, const std::string& wss_url);
    void start_impl(BookUpdateCallback cb);
    void stop_impl();
    std::string name_impl() const { return name_; }
private:
    std::string name_;
    std::string wss_url_;
    std::atomic<bool> running_{false};
    std::thread worker_;
    // Add WSS client state here
    OrderBookSide bids_{Side::Bid};
    OrderBookSide asks_{Side::Ask};
    uint64_t last_seq_ = 0;
    std::atomic<bool> need_resync_{true};
    void process_snapshot(const json& j);
    void process_delta(const json& j);
    void resync();
};

// === Policy-based design for generic programming ===

// Normalization policy: handles symbol, price, and size normalization
struct DefaultNormalizationPolicy {
    static double normalize_price(double price, int decimals) {
        double factor = std::pow(10.0, decimals);
        return std::round(price * factor) / factor;
    }
    static double normalize_size(double size, int decimals) {
        double factor = std::pow(10.0, decimals);
        return std::round(size * factor) / factor;
    }
    static std::string normalize_symbol(const std::string& symbol) {
        std::string s;
        for (char c : symbol) {
            if (!std::isspace(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '/') s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        if (s.find("XBT") != std::string::npos) s.replace(s.find("XBT"), 3, "BTC");
        if (s.find("BUSD") != std::string::npos) s.replace(s.find("BUSD"), 4, "USDT");
        if (s.find("USD") != std::string::npos && s.find("USDT") == std::string::npos) s.replace(s.find("USD"), 3, "USDT");
        while (!s.empty() && !std::isalnum(s.front())) s.erase(s.begin());
        while (!s.empty() && !std::isalnum(s.back())) s.pop_back();
        return s;
    }
};

// Error handling policy
struct DefaultErrorPolicy {
    static void handle_error(const std::string& msg) {
        std::cerr << "[ERROR] " << msg << std::endl;
    }
};

// Logging policy
struct DefaultLoggingPolicy {
    static void log(const std::string& msg) {
        std::cout << "[LOG] " << msg << std::endl;
    }
};

// Parsing policy for REST (stub)
struct RestParsingPolicy {
    static AggregatedOrderBook parse(const std::string& response) {
        AggregatedOrderBook book;
        // TODO: Implement real parsing
        return book;
    }
};

// Parsing policy for WSS (stub)
struct WssParsingPolicy {
    static AggregatedOrderBook parse(const std::string& message) {
        AggregatedOrderBook book;
        // TODO: Implement real parsing
        return book;
    }
};

// CRTP-based policy connector template
// NormalizationPolicy, ErrorPolicy, LoggingPolicy, ParsingPolicy
// Example usage: PolicyRestCEXConnector, PolicyWssCEXConnector

template <typename Derived, typename NormalizationPolicy, typename ErrorPolicy, typename LoggingPolicy, typename ParsingPolicy>
class GenericCEXConnector {
public:
    using BookUpdateCallback = std::function<void(const AggregatedOrderBook&)>;
    GenericCEXConnector(std::string name, std::string endpoint, int poll_interval_ms = 1000)
        : name_(std::move(name)), endpoint_(std::move(endpoint)), poll_interval_ms_(poll_interval_ms) {}
    // Static polymorphism: Derived must implement start/stop if needed
    void start(const BookUpdateCallback& cb) {
        LoggingPolicy::log("Starting connector for " + name_);
        // Example: Use NormalizationPolicy and ParsingPolicy
        (void)cb; // suppress unused warning
    }
    void stop() {
        LoggingPolicy::log("Stopping connector for " + name_);
    }
    [[nodiscard]] std::string name() const { return name_; }
    // Stub for thread pinning (platform-specific, not supported on macOS)
    void pin_thread_to_cpu(int /*cpu_id*/) {
#if defined(__linux__)
        // Linux-specific thread pinning code could go here
        // Example: pthread_setaffinity_np
#else
        // Not supported on this platform
#endif
    }
protected:
    std::string name_;
    std::string endpoint_;
    int poll_interval_ms_;
};

// Example typedefs for REST and WSS connectors
using PolicyRestCEXConnector = GenericCEXConnector<void, DefaultNormalizationPolicy, DefaultErrorPolicy, DefaultLoggingPolicy, RestParsingPolicy>;
using PolicyWssCEXConnector  = GenericCEXConnector<void, DefaultNormalizationPolicy, DefaultErrorPolicy, DefaultLoggingPolicy, WssParsingPolicy>;
