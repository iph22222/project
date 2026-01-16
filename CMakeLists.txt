cmake_minimum_required(VERSION 3.10)
project(domitory_solver LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB CONSTRAINT_SOURCES
    src/constraints/*.cpp
)

file(GLOB SOLVER_SOURCES
    src/solvers/*.cpp
)

add_library(thudorm STATIC
    src/state.cpp
    src/generator.cpp
    src/sha256.cpp
    src/registry.cpp
    src/register.cpp
    src/constraint.cpp
    src/plan_info.cpp
    src/schema.cpp
    src/layout.cpp
    src/store.cpp
    ${CONSTRAINT_SOURCES}
    ${SOLVER_SOURCES}
)

target_include_directories(thudorm
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

add_executable(thudorm_client
    src/main.cpp
    src/message_handler.cpp
    third_party/easywsclient/easywsclient.cpp
)
target_link_libraries(thudorm_client PRIVATE thudorm)

# Link Windows Socket library on Windows
if(WIN32)
    target_link_libraries(thudorm_client PRIVATE ws2_32)
endif()

add_executable(scoring_test
    src/scoring_test.cpp
)
target_link_libraries(scoring_test PRIVATE thudorm)
