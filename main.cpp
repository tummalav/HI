#include <iostream>
#include "cex_connector.hpp"
#include "aggregator.hpp"
#include "nlohmann_json.hpp"
#include <vector>
#include <memory>
#include <thread>
using ConnectorVariant = Aggregator::ConnectorVariant;
#include <fstream>

void RunServer(Aggregator& aggregator);

int main() {
    try {
        // Read config.json
        std::ifstream config_file("config.json");
        if (!config_file) {
            std::cerr << "Failed to open config.json" << std::endl;
            return 1;
        }
        nlohmann::json config;
        try {
            config_file >> config;
        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "JSON parse error: " << e.what() << std::endl;
            return 2;
        }
        Aggregator::NormalizationConfig normCfg;
        if (config.contains("normalization")) {
            nlohmann::json n = config["normalization"];
            normCfg.price_decimals = n.value("price_decimals", 2);
            normCfg.size_decimals = n.value("size_decimals", 6);
            normCfg.lot_size = n.value("lot_size", 0.000001);
            normCfg.outlier_threshold = n.value("outlier_threshold", 0.1);
            normCfg.min_size = n.value("min_size", 0.000001);
            normCfg.max_size = n.value("max_size", 1000.0);
        }
        std::vector<ConnectorVariant> cexs;
        try {
            for (const auto& cex : config["cexs"]) {
                std::string type = cex["type"];
                std::string name = cex["name"];
                if (type == "rest") {
                    std::string url = cex["url"];
                    int poll = cex.value("poll_interval_ms", 1000);
                    cexs.emplace_back(std::in_place_type<RestCEXConnector>, name, url, poll);
                } else if (type == "wss") {
                    std::string url = cex["url"];
                    cexs.emplace_back(std::in_place_type<WssCEXConnector>, name, url);
                } else if (type == "mock") {
                    cexs.emplace_back(std::in_place_type<MockCEXConnector>, name);
                } else {
                    std::cerr << "Unknown CEX connector type: " << type << std::endl;
                    return 3;
                }
            }
        } catch (const std::exception& e) {
            std::cerr << "Error constructing CEX connectors: " << e.what() << std::endl;
            return 4;
        }
        Aggregator aggregator(std::move(cexs), normCfg);
        try {
            aggregator.start();
            // Start gRPC server (blocking)
            RunServer(aggregator);
        } catch (const std::exception& e) {
            std::cerr << "Error running aggregator or gRPC server: " << e.what() << std::endl;
            aggregator.stop();
            return 5;
        }
        aggregator.stop();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Fatal error: " << e.what() << std::endl;
        return 10;
    } catch (...) {
        std::cerr << "Unknown fatal error occurred." << std::endl;
        return 11;
    }
}
