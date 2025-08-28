#include "cex_connector.hpp"
#include "utils.hpp"
#include <random>
#include <chrono>
#include <thread>
#include <iostream>
#include <mutex>
#include <nlohmann/json.hpp>
using json = nlohmann::json;

#ifdef USE_WEBSOCKETPP
#include <websocketpp/config/asio_no_tls_client.hpp>
#include <websocketpp/client.hpp>
#include <sstream>
#include <functional>
#endif

MockCEXConnector::MockCEXConnector(const std::string& n) : name_(n) {}

void MockCEXConnector::start(BookUpdateCallback cb) {
    running_ = true;
    worker_ = std::thread([this, cb]() {
        try {
            std::mt19937 rng(std::random_device{}());
            std::uniform_real_distribution<double> price_dist(25000, 30000);
            std::uniform_real_distribution<double> size_dist(0.1, 2.0);
            const size_t NUM_LEVELS = 10;
            while (running_) {
                AggregatedOrderBook book;
                // Generate random bids/asks
                std::vector<PriceLevel> bids, asks;
                for (size_t i = 0; i < NUM_LEVELS; ++i) {
                    double price = price_dist(rng) - i * 1.0;
                    double size = size_dist(rng);
                    bids.push_back({price, size});
                    price = price_dist(rng) + i * 1.0;
                    size = size_dist(rng);
                    asks.push_back({price, size});
                }
                book.bids.update(bids);
                book.asks.update(asks);
                book.timestamp = std::chrono::steady_clock::now(); // Set timestamp for latency benchmarking
                cb(book);
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        } catch (const std::exception& e) {
            std::cerr << "Exception in MockCEXConnector thread: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "Unknown exception in MockCEXConnector thread." << std::endl;
        }
    });
}

void MockCEXConnector::stop() {
    running_ = false;
    if (worker_.joinable()) worker_.join();
}

// Add a paused flag to indicate market suspension
class CEXConnectorWithState : public CEXConnector {
public:
    bool is_paused() const { return paused_; }
protected:
    std::atomic<bool> paused_{false};
};

// Example: Add error handling and reconnection logic to REST connector
RestCEXConnector::RestCEXConnector(const std::string& name, const std::string& rest_url, int poll_interval_ms)
    : name_(name), rest_url_(rest_url), poll_interval_ms_(poll_interval_ms) {}

void RestCEXConnector::start(BookUpdateCallback cb) {
    running_ = true;
    worker_ = std::thread([this, cb]() {
        try {
            int error_count = 0;
            const size_t NUM_LEVELS = 10;
            while (running_) {
                try {
                    // TODO: Replace with real HTTP GET using libcurl or similar
                    std::cout << "[REST] Polling " << rest_url_ << " for " << name_ << std::endl;
                    // Simulate error every 10 polls
                    if (++error_count % 10 == 0) throw std::runtime_error("Simulated REST error");
                    AggregatedOrderBook book;
                    std::vector<PriceLevel> bids, asks;
                    for (size_t i = 0; i < NUM_LEVELS; ++i) {
                        double price = normalize_price(25000 - i);
                        double size = normalize_size(1.0 + i);
                        bids.push_back({price, size});
                        asks.push_back({normalize_price(25001 + i), size});
                    }
                    book.bids.update(bids);
                    book.asks.update(asks);
                    book.timestamp = std::chrono::steady_clock::now(); // Set timestamp for latency benchmarking
                    cb(book);
                    error_count = 0;
                } catch (const std::exception& ex) {
                    std::cerr << "[REST] Error: " << ex.what() << ". Retrying after backoff..." << std::endl;
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                    if (++error_count > 5) {
                        std::cerr << "[REST] Too many errors, marking market as paused." << std::endl;
                        paused_ = true;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(poll_interval_ms_));
            }
        } catch (const std::exception& e) {
            std::cerr << "Exception in RestCEXConnector thread: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "Unknown exception in RestCEXConnector thread." << std::endl;
        }
    });
}

void RestCEXConnector::stop() {
    running_ = false;
    if (worker_.joinable()) worker_.join();
}

#ifdef USE_WEBSOCKETPP
// Real WebSocket implementation using websocketpp with reconnection and error handling
WssCEXConnector::WssCEXConnector(const std::string& name, const std::string& wss_url)
    : name_(name), wss_url_(wss_url) {}

void WssCEXConnector::start(BookUpdateCallback cb) {
    running_ = true;
    worker_ = std::thread([this, cb]() {
        typedef websocketpp::client<websocketpp::config::asio_client> client;
        client ws_client;
        ws_client.init_asio();
        int reconnect_attempts = 0;
        auto connect_and_run = [&]() {
            ws_client.set_message_handler([&](websocketpp::connection_hdl, client::message_ptr msg) {
                try {
                    auto payload = msg->get_payload();
                    auto j = json::parse(payload);
                    // Exchange-specific: check if this is a snapshot or delta
                    if (need_resync_) {
                        process_snapshot(j);
                        need_resync_ = false;
                    } else {
                        process_delta(j);
                    }
                    // After processing, publish the current book
                    AggregatedOrderBook book;
                    book.bids.update(bids_.snapshot());
                    book.asks.update(asks_.snapshot());
                    book.timestamp = std::chrono::steady_clock::now(); // Set timestamp for latency benchmarking
                    cb(book);
                } catch (...) {
                    std::cerr << "[WSS] Failed to parse message" << std::endl;
                    resync();
                }
            });
            ws_client.set_open_handler([&](websocketpp::connection_hdl) {
                std::cout << "[WSS] Connected to " << wss_url_ << std::endl;
                reconnect_attempts = 0;
                resync(); // Always resync on reconnect
            });
            ws_client.set_fail_handler([&](websocketpp::connection_hdl) {
                std::cerr << "[WSS] Connection failed to " << wss_url_ << ". Retrying..." << std::endl;
                paused_ = true;
                reconnect_attempts++;
            });
            ws_client.set_close_handler([&](websocketpp::connection_hdl) {
                std::cerr << "[WSS] Connection closed to " << wss_url_ << ". Retrying..." << std::endl;
                paused_ = true;
                reconnect_attempts++;
            });
            websocketpp::lib::error_code ec;
            auto con = ws_client.get_connection(wss_url_, ec);
            if (ec) {
                std::cerr << "[WSS] Connection error: " << ec.message() << std::endl;
                paused_ = true;
                return;
            }
            ws_client.connect(con);
            ws_client.run();
        };
        while (running_) {
            connect_and_run();
            if (!running_) break;
            std::this_thread::sleep_for(std::chrono::seconds(std::min(30, 1 + reconnect_attempts * 2)));
        }
    });
}

void WssCEXConnector::process_snapshot(const json& j) {
    // Exchange-specific: parse snapshot message
    // Example for Binance: { "lastUpdateId": 12345, "bids": [[price, size], ...], "asks": [[price, size], ...] }
    bids_ = OrderBookSide(Side::Bid);
    asks_ = OrderBookSide(Side::Ask);
    last_seq_ = 0;
    if (j.contains("lastUpdateId")) last_seq_ = j["lastUpdateId"].get<uint64_t>();
    if (j.contains("bids")) {
        std::vector<PriceLevel> bids;
        for (const auto& lvl : j["bids"]) {
            bids.push_back({std::stod(lvl[0].get<std::string>()), std::stod(lvl[1].get<std::string>())});
        }
        bids_.update(bids);
    }
    if (j.contains("asks")) {
        std::vector<PriceLevel> asks;
        for (const auto& lvl : j["asks"]) {
            asks.push_back({std::stod(lvl[0].get<std::string>()), std::stod(lvl[1].get<std::string>())});
        }
        asks_.update(asks);
    }
}

void WssCEXConnector::process_delta(const json& j) {
    // Exchange-specific: parse delta message
    // Example for Binance: { "u": 12346, "b": [[price, size], ...], "a": [[price, size], ...] }
    if (!j.contains("u")) return;
    uint64_t seq = j["u"].get<uint64_t>();
    if (last_seq_ && seq != last_seq_ + 1) {
        std::cerr << "[WSS] Sequence gap detected: " << last_seq_ << " -> " << seq << ". Resyncing..." << std::endl;
        resync();
        return;
    }
    last_seq_ = seq;
    if (j.contains("b")) {
        for (const auto& lvl : j["b"]) {
            double price = std::stod(lvl[0].get<std::string>());
            double size = std::stod(lvl[1].get<std::string>());
            if (size == 0) bids_.upsert(price, 0); // Remove level
            else bids_.upsert(price, size);
        }
    }
    if (j.contains("a")) {
        for (const auto& lvl : j["a"]) {
            double price = std::stod(lvl[0].get<std::string>());
            double size = std::stod(lvl[1].get<std::string>());
            if (size == 0) asks_.upsert(price, 0); // Remove level
            else asks_.upsert(price, size);
        }
    }
}

void WssCEXConnector::resync() {
    need_resync_ = true;
    last_seq_ = 0;
    bids_ = OrderBookSide(Side::Bid);
    asks_ = OrderBookSide(Side::Ask);
}

void WssCEXConnector::stop() {
    running_ = false;
    if (worker_.joinable()) worker_.join();
}
#endif
