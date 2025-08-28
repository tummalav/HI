#include "aggregator.grpc.pb.h"
#include <grpcpp/grpcpp.h>
#include <iostream>
#include <memory>

using grpc::Channel;
using grpc::ClientContext;
using grpc::Status;
using aggregator::AggregatorService;
using aggregator::AggregatedOrderBook;
using aggregator::SubscribeRequest;

class BBOClient {
public:
    BBOClient(std::shared_ptr<Channel> channel)
        : stub_(AggregatorService::NewStub(channel)) {}

    // Helper: Print Best Bid and Best Ask
    void printBBO(const aggregator::AggregatedOrderBook& book) {
        if (book.bids().levels_size() > 0 && book.asks().levels_size() > 0) {
            double best_bid = book.bids().levels(0).price();
            double best_ask = book.asks().levels(0).price();
            if (best_bid > best_ask) {
                std::cout << "[WARN] Crossed book: bid > ask!" << std::endl;
            }
            std::cout << "BBO: " << best_bid << " x " << best_ask << std::endl;
        } else {
            std::cout << "[INFO] Book empty." << std::endl;
        }
    }

    // Helper: Compute price at which a notional volume is reached
    // Returns 0 if not enough volume
    static double computeVolumeBand(const google::protobuf::RepeatedPtrField<aggregator::PriceLevel>& levels, double target_volume) {
        double cum_vol = 0;
        double price = 0;
        for (const auto& lvl : levels) {
            cum_vol += lvl.size();
            price = lvl.price();
            if (cum_vol >= target_volume) return price;
        }
        return 0;
    }

    // Helper: Print volume bands for a set of notional bands
    void printVolumeBands(const aggregator::AggregatedOrderBook& book, const std::vector<double>& bands) {
        std::cout << "Volume Bands:" << std::endl;
        for (double band : bands) {
            double bid_band = computeVolumeBand(book.bids().levels(), band);
            double ask_band = computeVolumeBand(book.asks().levels(), band);
            std::cout << "  " << band << ": Bid@" << bid_band << ", Ask@" << ask_band << std::endl;
        }
    }

    // Helper: Print price bands for BBO at given bps
    void printPriceBands(const aggregator::AggregatedOrderBook& book, const std::vector<double>& bps_bands) {
        if (book.bids().levels_size() > 0 && book.asks().levels_size() > 0) {
            double mid = 0.5 * (book.bids().levels(0).price() + book.asks().levels(0).price());
            std::cout << "Price Bands (bps from mid):" << std::endl;
            for (double bps : bps_bands) {
                double lower = mid * (1 - bps / 10000.0);
                double upper = mid * (1 + bps / 10000.0);
                std::cout << "  " << bps << "bps: [" << lower << ", " << upper << "]" << std::endl;
            }
        }
    }

    void PrintBBO() {
        SubscribeRequest req;
        ClientContext ctx;
        std::unique_ptr<grpc::ClientReader<AggregatedOrderBook>> reader(
            stub_->SubscribeOrderBook(&ctx, req));
        AggregatedOrderBook book;
        std::vector<double> volume_bands = {100000, 500000, 1000000, 5000000, 10000000}; // 1M, 5M, 10M, 50M, 100M
        std::vector<double> bps_bands = {50, 100, 200, 500, 1000}; // 50bps, 100bps, etc.
        while (reader->Read(&book)) {
            printBBO(book);
            printVolumeBands(book, volume_bands);
            printPriceBands(book, bps_bands);
            std::cout << "-----------------------------" << std::endl;
        }
        Status status = reader->Finish();
        if (!status.ok()) {
            std::cerr << "gRPC stream error: " << status.error_message() << std::endl;
        }
    }
private:
    std::unique_ptr<AggregatorService::Stub> stub_;
};

int main() {
    BBOClient client(grpc::CreateChannel("localhost:50051", grpc::InsecureChannelCredentials()));
    client.PrintBBO();
    return 0;
}
