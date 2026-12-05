cmake_minimum_required(VERSION 4.0)

project(KernelMPC561 C CXX ASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LIBRARIES_DIR	    ${CMAKE_SOURCE_DIR}/libs)

include(FetchContent)
include(cmake/Runtime.cmake)

FetchContent_Declare(
    EmbeddedIOServices
    GIT_REPOSITORY https://github.com/FL0WL0W/EmbeddedIOServices
    GIT_TAG        main
    GIT_PROGRESS   TRUE
    GIT_SHALLOW    TRUE
    SOURCE_DIR     ${LIBRARIES_DIR}/EmbeddedIOServices
)

FetchContent_MakeAvailable(EmbeddedIOServices)
target_link_libraries(EmbeddedIOServices PUBLIC e200_runtime)

set(EmbeddedIOServicesHardwareAbstraction_Path "${embeddedioservices_SOURCE_DIR}/HardwareAbstractions/MPC56x")
if(NOT EXISTS "${EmbeddedIOServicesHardwareAbstraction_Path}/include/MPC56xCANService.h")
    message(FATAL_ERROR "EmbeddedIOServices must contain HardwareAbstractions/MPC56x. Set FETCHCONTENT_SOURCE_DIR_EMBEDDEDIOSERVICES to the updated working copy.")
endif()
include_directories(${EmbeddedIOServicesHardwareAbstraction_Path}/include)
set(EmbeddedIOServiceHardwareAbstraction_SRCS
    ${EmbeddedIOServicesHardwareAbstraction_Path}/src/MPC56xCANService.cpp
    ${EmbeddedIOServicesHardwareAbstraction_Path}/src/MPC56xSPIService.cpp
)

# The loader must configure the external memory controller before entry.
set(MPC561_RAM_ORIGIN "0x00240000" CACHE STRING "E38 external 128 KB RAM base and entry address")
set(MPC561_SYSTEM_CLOCK_HZ "40000000" CACHE STRING "Inherited IMB3 clock in Hz")
set(MPC561_CAN_MODULE "0" CACHE STRING "TouCAN module: 0=A, 1=B, 2=C")
set(MPC561_TIMEBASE_HZ "1000000" CACHE STRING "Inherited E38 time-base clock in Hz")
set_property(CACHE MPC561_CAN_MODULE PROPERTY STRINGS 0 1 2)

include_directories(${CMAKE_SOURCE_DIR}/include)
file(GLOB_RECURSE SRCS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.cpp)
# Keep SHA-256 speed-optimized independently of the kernel's -Oz/LTO policy.
set_source_files_properties(src/SHA256.cpp PROPERTIES COMPILE_OPTIONS "-O3;-fno-lto")

set(MPC561_LINKER_SCRIPT "${CMAKE_SOURCE_DIR}/MPC561_RAM.ld")
add_executable(firmware.elf ${EmbeddedIOServiceHardwareAbstraction_SRCS} ${SRCS} startup_mpc561.S)
set_property(TARGET firmware.elf PROPERTY LINK_DEPENDS ${MPC561_LINKER_SCRIPT})
target_compile_definitions(firmware.elf PRIVATE MPC561
    MPC561_SYSTEM_CLOCK_HZ=${MPC561_SYSTEM_CLOCK_HZ}
    MPC561_TIMEBASE_HZ=${MPC561_TIMEBASE_HZ}
    MPC561_CAN_MODULE=${MPC561_CAN_MODULE})
# Address zero is valid memory-mapped external flash on this target.
target_compile_options(firmware.elf PRIVATE
    "$<$<COMPILE_LANGUAGE:C,CXX>:-fno-delete-null-pointer-checks>")
target_link_options(firmware.elf PRIVATE
    "LINKER:--defsym,MPC561_RAM_ORIGIN=${MPC561_RAM_ORIGIN}"
    "-T${MPC561_LINKER_SCRIPT}")
target_link_libraries(firmware.elf EmbeddedIOServices)

set(HEX_FILE "${CMAKE_CURRENT_BINARY_DIR}/Kernel-MPC561.hex")
set(BIN_FILE "${CMAKE_CURRENT_BINARY_DIR}/Kernel-MPC561.bin")
add_custom_command(TARGET firmware.elf POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O ihex $<TARGET_FILE:firmware.elf> "${HEX_FILE}"
    COMMAND "${CMAKE_OBJCOPY}" -O binary $<TARGET_FILE:firmware.elf> "${BIN_FILE}"
    COMMAND "${CMAKE_SIZE}" $<TARGET_FILE:firmware.elf>
    BYPRODUCTS "${HEX_FILE}" "${BIN_FILE}"
    VERBATIM
)
