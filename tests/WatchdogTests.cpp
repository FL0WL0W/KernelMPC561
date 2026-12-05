#include "MPC56xSPIService.h"
#include "ON20845-007Device.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (false)
using namespace MPC56x;
using Bytes = std::vector<std::uint8_t>;

constexpr MPC56xSPIServiceConfiguration Configuration = {
    40000000U, 5000000U, 0U, 16U, false, false, 300U, 800U, 0xEU,
};

struct RejectOnceSPI : EmbeddedIOServices::ISPIService
{
    bool Reject = true;
    Bytes First, Second;
    EmbeddedIOServices::spi_transfer_callback_t Completion;
    bool Ready() override { return true; }
    bool Transfer(const std::uint8_t* data, std::uint8_t*, std::size_t size,
                  EmbeddedIOServices::spi_transfer_callback_t completion) override
    {
        if (Reject) { First.assign(data, data + size); Reject = false; return false; }
        Second.assign(data, data + size);
        Completion = completion;
        return true;
    }
};

int main()
{
    unsigned passed = 0;
    auto test = [&](const char* name, auto body) {
        try { body(); ++passed; std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n'; std::exit(1);
        }
    };
    test("E38 SPI clock, pin direction, delays, and chip select pattern", [] {
        QSMCMRegisters registers = {};
        registers.Port = 0xA500U;
        MPC56xSPIService spi(Configuration, registers);
        CHECK(spi.Ready());
        CHECK(registers.Control0 == 0x8004U);
        CHECK(registers.PinAssignment == 0x7BU);
        CHECK(registers.DataDirection == 0x7EU);
        CHECK(registers.Port == 0xA578U);
        const std::uint8_t bytes[] = {0x6A,0,0,0,0,0};
        CHECK(spi.Transfer(bytes,nullptr,sizeof(bytes),{}));
        CHECK(registers.Control1 == 0x8C01U);
        CHECK(registers.Control2 == 0x0200U);
        CHECK(registers.Command[0] == 0xF1U);
        CHECK(registers.Command[1] == 0xF1U);
        CHECK(registers.Command[2] == 0x71U);
    });
    test("polling completes transfer once and copies receive data in wire order", [] {
        QSMCMRegisters registers = {}; MPC56xSPIService spi(Configuration,registers);
        const std::uint8_t transmit[] = {0x12,0x34,0x56,0x78}; std::uint8_t receive[4] = {};
        unsigned callbacks = 0;
        CHECK(spi.Transfer(transmit,receive,4U,[&] { ++callbacks; }));
        CHECK(!spi.Ready());
        CHECK(registers.Transmit[0] == 0x1234U && registers.Transmit[1] == 0x5678U);
        spi.Service(); CHECK(callbacks == 0U);
        registers.Receive[0] = 0xABCDU; registers.Receive[1] = 0x0123U;
        registers.Status = 0x80U; spi.Service();
        CHECK(spi.Ready() && callbacks == 1U && registers.Status == 0U);
        CHECK((registers.Control1 & 0x8000U) == 0U);
        CHECK(Bytes(receive,receive+4) == Bytes({0xAB,0xCD,1,0x23}));
        spi.Service(); CHECK(callbacks == 1U);
    });
    test("ON watchdog alternates E38 rolling phases with zero tail words", [] {
        QSMCMRegisters registers = {}; MPC56xSPIService spi(Configuration,registers);
        E78::ON20845_007Device on(spi,0x5400U);
        on.ServiceWatchdog();
        CHECK(registers.Transmit[0] == 0x6A00U);
        CHECK(registers.Transmit[1] == 0U && registers.Transmit[2] == 0U);
        on.ServiceWatchdog(); CHECK(registers.Transmit[0] == 0x6A00U);
        registers.Status = 0x80U; spi.Service();
        on.ServiceWatchdog(); CHECK(registers.Transmit[0] == 0x5400U);
        registers.Status = 0x80U; spi.Service();
        on.ServiceWatchdog(); CHECK(registers.Transmit[0] == 0x6A00U);
    });
    test("rejected watchdog transfer retains its previous rolling phase", [] {
        RejectOnceSPI spi; E78::ON20845_007Device on(spi,0x5400U);
        on.ServiceWatchdog(); on.ServiceWatchdog();
        CHECK(spi.First == Bytes({0x6A,0,0,0,0,0}));
        CHECK(spi.First == spi.Second);
        CHECK(bool(spi.Completion));
    });
    test("default ON device preserves the E78 watchdog payload", [] {
        RejectOnceSPI spi; E78::ON20845_007Device on(spi);
        on.ServiceWatchdog(); CHECK(spi.First == Bytes({0x54,0x2C,0,0,0,0}));
    });
    test("invalid SPI configurations and oversized frames are rejected", [] {
        QSMCMRegisters registers = {};
        auto invalid = Configuration; invalid.ChipSelectMask = 0x10U;
        MPC56xSPIService bad(invalid,registers); CHECK(!bad.Ready());
        MPC56xSPIService spi(Configuration,registers);
        std::uint8_t bytes[66] = {};
        CHECK(!spi.Transfer(bytes,nullptr,3U,{}));
        CHECK(!spi.Transfer(bytes,nullptr,sizeof(bytes),{}));
        CHECK(!spi.Transfer(nullptr,nullptr,4U,{}));
        CHECK(spi.Ready());
    });
    test("inherited QSPI transaction that never finishes fails bounded initialization", [] {
        QSMCMRegisters registers = {}; registers.Control1 = 0x8000U;
        MPC56xSPIService spi(Configuration,registers); CHECK(!spi.Ready());
    });
    std::cout << passed << " tests passed\n";
}
