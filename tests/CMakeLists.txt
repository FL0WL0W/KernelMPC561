cmake_minimum_required(VERSION 3.30)
project(MPC561FlashTests LANGUAGES CXX)
enable_testing()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set_source_files_properties(../src/SHA256.cpp PROPERTIES COMPILE_OPTIONS "-O3")
add_executable(MPC561FlashTests FlashServiceTests.cpp
    ../src/MPC561FlashService.cpp ../src/UDSService.cpp ../src/SHA256.cpp ../src/LZ4.cpp
    ../libs/EmbeddedIOServices/src/CommunicationService.cpp)
target_include_directories(MPC561FlashTests PRIVATE ../include ../libs/EmbeddedIOServices/include)
target_compile_features(MPC561FlashTests PRIVATE cxx_std_17)
target_compile_definitions(MPC561FlashTests PRIVATE MPC561 MPC561_TIMEBASE_HZ=1000000)
target_compile_options(MPC561FlashTests PRIVATE -Wall -Wextra)
add_test(NAME MPC561FlashTests COMMAND MPC561FlashTests)

add_executable(MPC561WatchdogTests WatchdogTests.cpp ../src/ON20845-007Device.cpp
    ../libs/EmbeddedIOServices/HardwareAbstractions/MPC56x/src/MPC56xSPIService.cpp)
target_include_directories(MPC561WatchdogTests PRIVATE ../include
    ../libs/EmbeddedIOServices/include
    ../libs/EmbeddedIOServices/HardwareAbstractions/MPC56x/include)
target_compile_features(MPC561WatchdogTests PRIVATE cxx_std_17)
target_compile_options(MPC561WatchdogTests PRIVATE -Wall -Wextra)
add_test(NAME MPC561WatchdogTests COMMAND MPC561WatchdogTests)

add_executable(SHA256Vectors SHA256Vectors.cpp ../src/SHA256.cpp)
target_include_directories(SHA256Vectors PRIVATE ../include)
target_compile_features(SHA256Vectors PRIVATE cxx_std_17)
target_compile_definitions(SHA256Vectors PRIVATE MPC561)
add_test(NAME SHA256Vectors COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/CheckSHA256.py $<TARGET_FILE:SHA256Vectors>)
