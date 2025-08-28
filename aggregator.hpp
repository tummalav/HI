#pragma once
#include "order_book.hpp"
#include "cex_connector.hpp"
#include <vector>
#include <atomic>
#include <memory>
#include <thread>
#include <functional>
#include <shared_mutex>
#include <chrono>
#include <array>
#include <queue>
#include <mutex>
#include <variant>

// Aggregator merges books from 3 CEXs and exposes atomic snapshot
class Aggregator {
public:
    using SnapshotCallback = std::function<void(const AggregatedOrderBook&)>;

    struct NormalizationConfig {
        int price_decimals = 2;
        int size_decimals = 6;
        double lot_size = 0.000001;
        double outlier_threshold = 0.1;
        double min_size = 0.000001;
        double max_size = 1000;
    };

    using ConnectorVariant = std::variant<MockCEXConnector, RestCEXConnector, WssCEXConnector>;

    Aggregator(std::vector<ConnectorVariant>&& cexs, const NormalizationConfig& normCfg);
    ~Aggregator();

    void start();
    void stop();

    // Get atomic snapshot for gRPC clients
    AggregatedOrderBook snapshot() const;

    // Register callback for book updates (for gRPC push)
    void register_callback(SnapshotCallback cb);

private:
    void on_cex_update(size_t idx, const AggregatedOrderBook& book);
    void merge_books();

    std::vector<ConnectorVariant> cexs_;
    std::array<AggregatedOrderBook, 3> books_;
    std::array<std::chrono::steady_clock::time_point, 3> last_update_{};
    mutable std::shared_mutex books_mutex_;
    AggregatedOrderBook merged_book_;
    std::atomic<bool> running_{false};
    std::thread merge_thread_;
    SnapshotCallback cb_;
    NormalizationConfig normCfg_;

    // Simple thread-safe queue for demonstration (replace with lock-free queue for production)
    template<typename T>
    class ThreadSafeQueue {
    public:
        void push(const T& value) {
            std::lock_guard<std::mutex> lock(mtx_);
            q_.push(value);
        }
        bool try_pop(T& value) {
            std::lock_guard<std::mutex> lock(mtx_);
            if (q_.empty()) return false;
            value = std::move(q_.front());
            q_.pop();
            return true;
        }
    private:
        std::queue<T> q_;
        std::mutex mtx_;
    };

    // Lock-free queue for updates (replace ThreadSafeQueue with a true lock-free queue for production)
    ThreadSafeQueue<std::pair<size_t, AggregatedOrderBook>> update_queue_;

    // TODO: Pin merge_thread_ to a specific CPU core/NUMA node for better performance
    //       (see std::thread::native_handle and OS-specific APIs)
};
