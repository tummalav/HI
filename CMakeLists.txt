cmake_minimum_required(VERSION 3.14)
project(HI)

set(CMAKE_CXX_STANDARD 20)

find_package(Protobuf REQUIRED)
find_package(gRPC REQUIRED)
find_package(nlohmann_json 3.2.0 REQUIRED)

set(PROTO_SRC aggregator.proto)
protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS ${PROTO_SRC})
grpc_generate_cpp(GRPC_SRCS GRPC_HDRS ${PROTO_SRC})

add_library(core
    order_book.hpp
    cex_connector.cpp
    aggregator.cpp
    aggregator.hpp
    cex_connector.hpp
)

add_executable(HI main.cpp ${PROTO_SRCS} ${PROTO_HDRS} ${GRPC_SRCS} ${GRPC_HDRS})
target_link_libraries(HI PRIVATE core gRPC::grpc++ protobuf::libprotobuf nlohmann_json::nlohmann_json)

add_executable(bbo_client bbo_client.cpp ${PROTO_SRCS} ${PROTO_HDRS} ${GRPC_SRCS} ${GRPC_HDRS})
target_link_libraries(bbo_client PRIVATE core gRPC::grpc++ protobuf::libprotobuf)

# GoogleTest integration
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
)
# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()
add_executable(aggregator_gtest aggregator_gtest.cpp aggregator.cpp cex_connector.cpp order_book.hpp aggregator.hpp cex_connector.hpp)
target_link_libraries(aggregator_gtest PRIVATE gtest_main core)
add_test(NAME aggregator_gtest COMMAND aggregator_gtest)
