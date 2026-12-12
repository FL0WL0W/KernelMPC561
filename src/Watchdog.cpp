#include "Watchdog.h"
#include "MPC56xSPIService.h"
#include "ON20845-007Device.h"

#include <cstdint>

extern "C" std::uint32_t MPC561ReadTimebase();

namespace
{
    static_assert(MPC561_TIMEBASE_HZ >= 1000U);
    constexpr std::uint32_t PeriodTicks = (MPC561_TIMEBASE_HZ / 1000U) * 3U;

#if defined(ECU_E38)
    constexpr std::uint8_t ChipSelectMask = 0x0EU; // ROM command bytes D1/C1.
#elif defined(ECU_E67)
    constexpr std::uint8_t ChipSelectMask = 0x01U; // ROM command bytes DE/CE.
#else
#error Select an MPC561 ECU variant
#endif

    constexpr MPC56x::MPC56xSPIServiceConfiguration Configuration = {
        MPC561_SYSTEM_CLOCK_HZ, 5000000U, 0U, 16U, false, false,
        300U, 800U, ChipSelectMask,
    };

    MPC56x::MPC56xSPIService* spi;
    E78::ON20845_007Device* watchdog;
    std::uint32_t lastFeed;

    void FeedWatchdog()
    {
        auto& swsr = *reinterpret_cast<volatile std::uint16_t*>(0x002FC00EU);
        swsr = 0x556CU;
        swsr = 0xAA39U;
        asm volatile("sync" ::: "memory");
        watchdog->ServiceWatchdog();
    }
}

void InitializeWatchdog()
{
    static MPC56x::MPC56xSPIService service(Configuration);
    if (!service.Ready())
        for (;;) asm volatile("" ::: "memory");

    // Seed the previous phase so the first transfer sends 6A00, then 5400.
    static E78::ON20845_007Device device(service, 0x5400U);
    spi = &service;
    watchdog = &device;
    FeedWatchdog();
}

void StartWatchdogPeriod()
{
    lastFeed = MPC561ReadTimebase();
}

void PollWatchdog()
{
    spi->Service();
    const auto now = MPC561ReadTimebase();
    if (static_cast<std::uint32_t>(now - lastFeed) >= PeriodTicks)
    {
        FeedWatchdog();
        lastFeed = now;
    }
}
