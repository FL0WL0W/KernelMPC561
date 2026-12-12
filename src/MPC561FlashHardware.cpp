#include "MPC561FlashService.h"

extern "C" std::uint32_t MPC561ReadTimebase();

namespace E38
{
    std::uint32_t MPC561FlashHardware::Read32(std::uint32_t address)
    {
        return *reinterpret_cast<const volatile std::uint32_t*>(address);
    }

    void MPC561FlashHardware::Write32(std::uint32_t address, std::uint32_t value)
    {
        *reinterpret_cast<volatile std::uint32_t*>(address) = value;
        asm volatile("sync" ::: "memory");
    }

    std::uint8_t MPC561FlashHardware::Read8(std::uint32_t address)
    {
        return *reinterpret_cast<const volatile std::uint8_t*>(address);
    }

    void MPC561FlashHardware::Write8(std::uint32_t address, std::uint8_t value)
    {
        *reinterpret_cast<volatile std::uint8_t*>(address) = value;
        asm volatile("sync" ::: "memory");
    }

    const volatile std::uint8_t* MPC561FlashHardware::ReadPointer(std::uint32_t address)
    {
        return reinterpret_cast<const volatile std::uint8_t*>(address);
    }

    void MPC561FlashHardware::Synchronize()
    {
        asm volatile("sync\nisync" ::: "memory");
    }

    std::uint32_t MPC561FlashHardware::ReadTimebase()
    {
        return MPC561ReadTimebase();
    }
}
