#include "MPC56xCANService.h"
#include "MPC561FlashService.h"
#include "MPC56xSPIService.h"
#include "ON20845-007Device.h"
#include "UDSService.h"
#include <cstddef>
#include <cstdint>

using namespace EmbeddedIOServices;
using namespace MPC56x;

extern "C" std::uint32_t MPC561ReadTimebase();
extern "C" [[noreturn]] void ExitToBootloaderUploadRoutine();

namespace
{
    static_assert(MPC561_CAN_MODULE >= 0 && MPC561_CAN_MODULE <= 2);
    constexpr CANModule KernelCAN = static_cast<CANModule>(MPC561_CAN_MODULE);
    constexpr std::uint8_t KernelBus = MPC561_CAN_MODULE;
    static_assert(MPC561_TIMEBASE_HZ >= 1000U);
    constexpr std::uint32_t WatchdogPeriodTicks = (MPC561_TIMEBASE_HZ / 1000U) * 3U;
    constexpr MPC56xSPIServiceConfiguration ONConfiguration = {
        MPC561_SYSTEM_CLOCK_HZ, 5000000U, 0U, 16U, false, false,
        300U, 800U, 0x0EU,
    };

    std::uint32_t ReadTimebase()
    {
        return MPC561ReadTimebase();
    }

    void ServiceWatchdog(E78::ON20845_007Device& on20845)
    {
        auto& swsr = *reinterpret_cast<volatile std::uint16_t*>(0x002FC00EU);
        swsr = 0x556CU;
        swsr = 0xAA39U;
        asm volatile("sync" ::: "memory");
        on20845.ServiceWatchdog();
    }
}

extern "C" int main()
{
    // Startup disables interrupts. CAN, QSPI, and watchdogs are polled here.
    // Clocks and external RAM retain the bootloader's configuration.
    MPC56xSPIService on20845SPI(ONConfiguration);
    if (!on20845SPI.Ready())
        for (;;) asm volatile("" ::: "memory");
    // Seed the previous phase so the first transfer sends 6A00, then 5400.
    E78::ON20845_007Device on20845(on20845SPI, 0x5400U);
    ServiceWatchdog(on20845);
    auto& can = MPC56xCANService::Instance();
    if (!can.Initialize(KernelCAN, MPC561_SYSTEM_CLOCK_HZ, CANBaudRate::Kbps500, true))
        for (;;) asm volatile("" ::: "memory");
    ICommunicationService* const isotp = can.GetISOTPService(
        {0x7E0U, KernelBus}, {0x7E8U, KernelBus});
    // E38 CS0 maps 2 MiB of external flash; CS2 maps the kernel's RAM.
    extern unsigned char __RAM_START[], __RAM_END[];
    const E78::UDSMemoryRegion readRegions[] = {
        {0x00000000U, 0x00200000U, false},
        {static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(__RAM_START)),
         static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(__RAM_END) -
             reinterpret_cast<std::uintptr_t>(__RAM_START)), false},
        {0x003F8000U, 0x00008000U, false},
    };
    const E78::UDSMemoryRegion writeRegions[] = {
        {0x00000000U, E38::MPC561FlashService::FlashSize, true},
    };
    // Fixed write queues live in BSS rather than on the EABI stack.
    static E38::MPC561FlashHardware flashHardware;
    Kernel::SHA256 flashHash;
    static E38::MPC561FlashService flashService(flashHardware, flashHash);
    E78::UDSService uds(*isotp, readRegions, sizeof(readRegions) / sizeof(readRegions[0]),
        writeRegions, sizeof(writeRegions) / sizeof(writeRegions[0]),
        [](std::uint32_t address, const std::uint8_t* data, std::size_t length,
           E78::UDSFlashWriteCompletion completion) {
            return flashService.QueueWrite(address, data, length, completion);
        }, ExitToBootloaderUploadRoutine,
        [](std::uint8_t subFunction, std::uint16_t identifier,
           const std::uint8_t* options, std::size_t length, const E78::UDSSendFunction& send) {
            return flashService.HandleRoutineControl(subFunction, identifier, options, length, send);
        }, [] { return flashService.FlashBusy(); });
    const std::uint8_t ready[] = {0x99U};
    if (isotp->Ready()) isotp->Send(ready, sizeof(ready));
    std::uint32_t lastWatchdog = ReadTimebase();
    for (;;)
    {
        can.Poll(KernelCAN);
        on20845SPI.Service();
        const auto now = ReadTimebase();
        if (static_cast<std::uint32_t>(now - lastWatchdog) >= WatchdogPeriodTicks)
        {
            ServiceWatchdog(on20845);
            lastWatchdog = now;
        }
        if (flashService.FlashBusy() || isotp->Ready())
            flashService.Service();
    }
}
