#include "aggregator.grpc.pb.h"
#include "aggregator.hpp"
#include <grpcpp/grpcpp.h>
#include <thread>
#include <memory>
#include <atomic>

using grpc::Server;
using grpc::ServerBuilder;
using grpc::ServerContext;
using grpc::ServerWriter;
using grpc::Status;
using aggregator::AggregatorService;
using aggregator::AggregatedOrderBook;
using aggregator::SubscribeRequest;

class AggregatorServiceImpl final : public AggregatorService::Service {
public:
    AggregatorServiceImpl(Aggregator& agg) : aggregator_(agg) {}

    Status SubscribeOrderBook(ServerContext* context, const SubscribeRequest*,
                             ServerWriter<AggregatedOrderBook>* writer) override {
        std::atomic<bool> running{true};
        // Register a callback to push updates
        aggregator_.register_callback([&](const ::AggregatedOrderBook& book) {
            if (!running.load()) return;
            // Convert to proto
            aggregator::AggregatedOrderBook proto_book;
            for (const auto& lvl : book.bids.snapshot()) {
                if (lvl.price == 0) break;
                auto* pl = proto_book.mutable_bids()->add_levels();
                pl->set_price(lvl.price);
                pl->set_size(lvl.size);
            }
            for (const auto& lvl : book.asks.snapshot()) {
                if (lvl.price == 0) break;
                auto* pl = proto_book.mutable_asks()->add_levels();
                pl->set_price(lvl.price);
                pl->set_size(lvl.size);
            }
            writer->Write(proto_book);
        });
        // Wait until client disconnects
        while (!context->IsCancelled()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        running = false;
        return Status::OK;
    }
private:
    Aggregator& aggregator_;
};

void RunServer(Aggregator& aggregator) {
    std::string server_address("0.0.0.0:50051");
    AggregatorServiceImpl service(aggregator);
    ServerBuilder builder;
    builder.AddListeningPort(server_address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);
    std::unique_ptr<Server> server(builder.BuildAndStart());
    std::cout << "Aggregator gRPC server listening on " << server_address << std::endl;
    server->Wait();
}

