#include "MPC561FlashService.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (false)
using E38::MPC561FlashService;
using Bytes = std::vector<std::uint8_t>;
using Messages = std::vector<Bytes>;

struct Device : E38::MPC561FlashIO
{
    Bytes Memory = Bytes(MPC561FlashService::FlashSize, 0xFFU);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> Writes;
    std::uint32_t BR0 = 0x149U, Manufacturer = 1U, DeviceID = 0x7EU, Extended = 8U;
    std::uint8_t GPIO = 0xA1U;
    bool AutoSelect = false, Armed = false, ProgramTimeout = false;
    bool EraseTimeout = false, EraseError = false, PartialErase = false;
    bool Erasing = false, Bypass = false, BypassReset = false, HoldErase = false;
    unsigned EraseStage = 0;
    std::uint32_t Timebase = 0, TimeStep = 100;
    unsigned EraseStatusReads = 0, DelayedEraseReads = 0;
    std::uint32_t EraseAddress = 0, EraseCommandTime = 0;
    unsigned Programs = 0, Erases = 0;
    unsigned HashReads[MPC561FlashService::BlockCount] = {};
    unsigned FlashByteReads = 0;

    std::uint32_t Read32(std::uint32_t address) override
    {
        if (address == 0x2FC100U) return BR0;
        if (AutoSelect)
        {
            if (address == 0U) return Manufacturer;
            if (address == 4U) return DeviceID;
            if (address == 0x38U) return Extended;
            if (address == 0x3CU) return 1U;
        }
        const bool selectingSector = DelayedEraseReads && Timebase - EraseCommandTime < 100U;
        if (Erasing && !selectingSector && (EraseError || EraseTimeout || HoldErase || DelayedEraseReads))
        {
            const auto toggle = (EraseStatusReads++ & 1U) ? 0x40U : 0U;
            if (DelayedEraseReads && --DelayedEraseReads == 0U)
            {
                for (unsigned i = 0; i < MPC561FlashService::BlockCount; ++i)
                {
                    const auto block = MPC561FlashService::GetBlock(i);
                    if (block.Address == EraseAddress)
                        std::fill_n(Memory.begin() + block.Address, block.Length, 0xFFU);
                }
            }
            return toggle | (EraseError ? 0x20U : 0U);
        }
        CHECK(address <= Memory.size() - 4U);
        return (std::uint32_t(Memory[address]) << 24U) |
               (std::uint32_t(Memory[address + 1]) << 16U) |
               (std::uint32_t(Memory[address + 2]) << 8U) | Memory[address + 3];
    }

    void Write32(std::uint32_t address, std::uint32_t value) override
    {
        Writes.push_back({address, value});
        if (address == 0x2FC100U) { BR0 = value; return; }
        CHECK((BR0 & 0x100U) == 0U);
#if defined(ECU_E67)
        CHECK(GPIO == 0xADU);
#else
        CHECK(GPIO == 0xA9U);
#endif
        if (Armed)
        {
            Armed = false;
            ++Programs;
            if (!ProgramTimeout)
                for (unsigned i = 0; i < 4U; ++i)
                    Memory.at(address + i) &= static_cast<std::uint8_t>(value >> (24U - 8U * i));
            return;
        }
        if (Bypass)
        {
            if (BypassReset)
            {
                CHECK(value == 0U);
                Bypass = false; BypassReset = false;
            }
            else if (value == 0x90U) BypassReset = true;
            else { CHECK(value == 0xA0U); Armed = true; }
            return;
        }
        if (address == 0U && value == 0xF0U)
        { AutoSelect = false; Erasing = false; EraseStage = 0U; return; }
        if (EraseStage == 5U && value == 0x30U)
        {
            ++Erases;
            Erasing = true;
            EraseAddress = address;
            EraseCommandTime = Timebase;
            EraseStage = 0U;
            for (unsigned i = 0; i < MPC561FlashService::BlockCount; ++i)
            {
                const auto block = MPC561FlashService::GetBlock(i);
                if (block.Address != address) continue;
                if (!EraseTimeout && !EraseError && !DelayedEraseReads)
                    std::fill_n(Memory.begin() + address, PartialErase ? 4U : block.Length, 0xFFU);
                return;
            }
            CHECK(false);
        }
        if (address == 0x1554U && value == 0xAAU) { EraseStage = EraseStage == 3U ? 4U : 1U; return; }
        if (address == 0xAA8U && value == 0x55U) { EraseStage = EraseStage == 4U ? 5U : 2U; return; }
        CHECK(address == 0x1554U && EraseStage == 2U);
        if (value == 0x90U) AutoSelect = true;
        else if (value == 0x20U) Bypass = true;
        else CHECK(value == 0x80U);
        EraseStage = value == 0x80U ? 3U : 0U;
    }

    std::uint8_t Read8(std::uint32_t address) override
    {
        if (address == 0x2FC028U) return GPIO;
        ++FlashByteReads;
        return Memory.at(address);
    }
    const volatile std::uint8_t* ReadPointer(std::uint32_t address) override
    {
        CHECK(!AutoSelect && !Erasing && !Armed && !Bypass);
        CHECK(address < Memory.size());
        for (unsigned i = 0; i < MPC561FlashService::BlockCount; ++i)
        {
            const auto block = MPC561FlashService::GetBlock(i);
            if (address >= block.Address && address < block.Address + block.Length)
            { ++HashReads[i]; break; }
        }
        return Memory.data() + address;
    }
    void Write8(std::uint32_t address, std::uint8_t value) override
    { CHECK(address == 0x2FC028U); GPIO = value; }
    void Synchronize() override {}
    std::uint32_t ReadTimebase() override { return Timebase += TimeStep; }
    void CheckRestored() { CHECK(BR0 == 0x149U); CHECK(GPIO == 0xA1U); CHECK(!AutoSelect && !Erasing && !Armed && !Bypass && !BypassReset); }
    auto FlashWrites() const
    {
        auto result = Writes;
        result.erase(std::remove_if(result.begin(), result.end(), [](auto w) {
            return w.first >= MPC561FlashService::FlashSize;
        }), result.end());
        return result;
    }
};

E78::UDSSendFunction Capture(Messages& messages)
{
    return [&messages](const void* data, std::size_t size) {
        auto bytes = static_cast<const std::uint8_t*>(data);
        messages.emplace_back(bytes, bytes + size);
    };
}

void Drain(MPC561FlashService& service, unsigned limit = 100000U)
{
    for (unsigned i = 0; i < limit && !service.Ready(); ++i) service.Service();
}

Messages Inventory(MPC561FlashService& service)
{
    Messages messages;
    CHECK(service.HandleRoutineControl(1U,0xFF00U,nullptr,0U,Capture(messages)));
    Drain(service);
    Messages records;
    for (const auto& message : messages) if (message[0] == 0x71U) records.push_back(message);
    CHECK(records.size() == MPC561FlashService::BlockCount);
    return records;
}

void CheckDigest(const Bytes& record, const Device& io, unsigned blockID)
{
    const auto block = MPC561FlashService::GetBlock(blockID);
    Kernel::SHA256 hash;
    hash.Update(io.Memory.data() + block.Address, block.Length);
    std::uint8_t digest[32]; hash.Final(digest);
    CHECK(std::equal(digest, digest + 32, record.begin() + 14));
}

struct Communication : EmbeddedIOServices::ICommunicationService
{
    Messages Replies;
    void Send(const void* data, std::size_t size) override { Capture(Replies)(data, size); }
    void Request(Bytes bytes) { Receive(bytes.data(), bytes.size()); }
};

int main()
{
    unsigned passed = 0;
    auto test = [&](const char* name, auto body) {
        try { body(); ++passed; std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { std::cerr << "FAIL " << name << ": " << e.what() << '\n'; std::exit(1); }
    };

    test("sector geometry covers 2 MiB without gaps", [] {
        std::uint32_t address = 0;
        unsigned small = 0, large = 0;
        for (unsigned i = 0; i < 46U; ++i)
        {
            auto b = MPC561FlashService::GetBlock(i);
            CHECK(b.Address == address);
            small += b.Length == 8192U;
            large += b.Length == 65536U;
            address += b.Length;
        }
        CHECK(address == 0x200000U && small == 16U && large == 30U);
        CHECK(MPC561FlashService::GetBlock(46U).Length == 0U);
    });
    test("probe command sequence and controller restoration", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        CHECK(service.Probe()); io.CheckRestored();
        const std::vector<std::pair<std::uint32_t, std::uint32_t>> expected = {
            {0x1554U, 0xAAU}, {0xAA8U, 0x55U}, {0x1554U, 0x90U}, {0U, 0xF0U}};
        CHECK(io.FlashWrites() == expected);
    });
    test("unknown extended device ID cannot be programmed", [] {
        Device io; io.Extended = 9U; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        const Bytes data = {1,2,3,4}; bool complete = false;
        CHECK(service.QueueWrite(0x1000, data.data(), data.size(), [&](bool ok) { CHECK(!ok); complete = true; }));
        service.Service(); CHECK(complete && io.Programs == 0U); io.CheckRestored();
    });
    test("reject bad ranges, overflow, alignment and empty writes before IO", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); Bytes data(4100U);
        const auto done = [](bool) {};
        for (auto address : {1U, 0x200000U, 0xFFFFFFFCU}) CHECK(!service.QueueWrite(address, data.data(), 4U, done));
        for (auto length : {0U, 1U, 3U, 4100U}) CHECK(!service.QueueWrite(0U, data.data(), length, done));
        CHECK(!service.QueueWrite(0U, nullptr, 4U, done)); CHECK(io.Writes.empty());
    });
    test("program uses unlock bypass and copies queued data", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); CHECK(service.Probe()); io.Writes.clear();
        Bytes data = {0x12,0x34,0x56,0x78}; bool complete = false;
        CHECK(service.QueueWrite(0x1000, data.data(), 4U, [&](bool ok) { CHECK(ok); complete = true; }));
        data.assign(4U, 0U); CHECK(!complete); Drain(service);
        CHECK(complete && io.Read32(0x1000U) == 0x12345678U); io.CheckRestored();
        const std::vector<std::pair<std::uint32_t, std::uint32_t>> expected = {
            {0x1554U,0xAAU},{0xAA8U,0x55U},{0x1554U,0x20U},
            {0U,0xA0U},{0x1000U,0x12345678U},{0U,0x90U},{0U,0U},{0U,0xF0U}};
        CHECK(io.FlashWrites() == expected);
    });
    test("bypass enters once per chunk and treats command-like values as data", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        CHECK(service.Probe()); io.Writes.clear();
        const Bytes data = {0,0,0,0x90, 0,0,0,0, 0,0,0,0xA0, 0,0,0,0xF0};
        unsigned completed = 0;
        for (unsigned chunk = 0; chunk < 2; ++chunk)
            CHECK(service.QueueWrite(chunk * 16U, data.data(), data.size(),
                [&](bool ok) { CHECK(ok); io.CheckRestored(); ++completed; }));
        Drain(service);
        CHECK(service.Ready() && completed == 2U && io.Programs == 8U);
        CHECK(std::equal(data.begin(), data.end(), io.Memory.begin()));
        CHECK(std::equal(data.begin(), data.end(), io.Memory.begin() + 16));
        CHECK(io.FlashWrites().size() == 2U * (3U + 2U * 4U + 2U + 1U));
    });
    test("unchanged words never enter bypass or issue program commands", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        CHECK(service.Probe()); io.Writes.clear();
        const Bytes data(16U, 0xFFU); bool complete = false;
        CHECK(service.QueueWrite(0U, data.data(), data.size(),
            [&](bool ok) { CHECK(ok); complete = true; }));
        Drain(service);
        CHECK(complete && io.Programs == 0U); io.CheckRestored();
        const std::vector<std::pair<std::uint32_t,std::uint32_t>> expected = {{0U,0xF0U}};
        CHECK(io.FlashWrites() == expected);
    });
    test("program failure cancels queued work and restores protection", [] {
        Device io; io.ProgramTimeout = true; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Bytes data(4U, 0U); unsigned failures = 0;
        for (unsigned i = 0; i < service.ProgramQueueSlots; ++i)
            CHECK(service.QueueWrite(0x1000U + i*4U, data.data(), 4U, [&](bool ok) { CHECK(!ok); ++failures; }));
        CHECK(!service.QueueWrite(0x1000U + service.ProgramQueueSlots*4U, data.data(), 4U, [](bool) {}));
        Drain(service, 2000U); CHECK(failures == service.ProgramQueueSlots && io.Programs == 1U); io.CheckRestored();
    });
    test("17 write slots buffer a full 64 KiB sector while erase remains active", [] {
        Device io; io.HoldErase = true; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        static_assert(MPC561FlashService::ProgramQueueSlots == 17U);
        const std::uint8_t id = 8U; const auto block = service.GetBlock(id);
        std::fill_n(io.Memory.begin()+block.Address,block.Length,0U);
        Messages messages;
        CHECK(service.HandleRoutineControl(1U,0xFF01U,&id,1U,Capture(messages)));
        service.Service(); CHECK(service.FlashBusy());
        Bytes expected(block.Length);
        for (unsigned i = 0; i < expected.size(); ++i) expected[i] = static_cast<std::uint8_t>(i*37U+i/256U);
        unsigned completed = 0, queued = 0;
        for (unsigned offset = 0; offset < block.Length; offset += 4000U)
        {
            const auto length = std::min(4000U,block.Length-offset);
            const auto sequence = queued++;
            CHECK(service.QueueWrite(block.Address+offset,expected.data()+offset,length,
                [&,sequence](bool ok) { CHECK(ok); CHECK(completed++ == sequence); }));
            service.Service(); CHECK(service.FlashBusy() && completed == 0U && io.Programs == 0U);
        }
        CHECK(queued == 17U);
        CHECK(!service.QueueWrite(block.Address+block.Length,expected.data(),4U,[](bool) {}));
        io.HoldErase = false; Drain(service);
        CHECK(service.Ready() && completed == 17U && io.Erases == 1U); io.CheckRestored();
        CHECK(std::equal(expected.begin(),expected.end(),io.Memory.begin()+block.Address));
        const auto records = Inventory(service); CheckDigest(records[id],io,id);
    });
    test("write queue wraps while requests remain pending and preserves callback order", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        unsigned completed = 0;
        auto queue = [&](unsigned sequence) {
            const Bytes data = {0x12U,0x34U,0x56U,static_cast<std::uint8_t>(sequence)};
            CHECK(service.QueueWrite(0x1000U+sequence*4U,data.data(),data.size(),
                [&,sequence](bool ok) { CHECK(ok); CHECK(completed++ == sequence); }));
        };
        for (unsigned i = 0; i < service.ProgramQueueSlots; ++i) queue(i);
        while (completed < 3U) service.Service();
        for (unsigned i = 17U; i < 20U; ++i) queue(i);
        const Bytes extra(4U,0U);
        CHECK(!service.QueueWrite(0x2000U,extra.data(),extra.size(),[](bool) {}));
        Drain(service); CHECK(service.Ready() && completed == 20U); io.CheckRestored();
        for (unsigned i = 0; i < 20U; ++i) CHECK(io.Read32(0x1000U+i*4U) == (0x12345600U|i));
    });
    test("zero-to-one programming fails without issuing a program command", [] {
        Device io; std::fill_n(io.Memory.begin()+0x1000U,4U,0U); Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Bytes data(4U,0xFFU); bool failed = false;
        CHECK(service.QueueWrite(0x1000U,data.data(),4U,[&](bool ok) { failed = !ok; }));
        Drain(service,10U); CHECK(failed && io.Programs == 0U); io.CheckRestored();
    });
    test("sector erase commands and full-sector verification", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); CHECK(service.Probe()); io.Writes.clear();
        std::fill_n(io.Memory.begin()+0x10000U,0x10000U,0U);
        Messages messages; std::uint8_t block = 8U;
        CHECK(service.HandleRoutineControl(1U,0xFF01U,&block,1U,Capture(messages))); Drain(service);
        CHECK(service.Ready() && io.Erases == 1U); io.CheckRestored();
        CHECK(messages.front().back() == 0U && messages.back().back() == 2U);
        const std::vector<std::pair<std::uint32_t,std::uint32_t>> expected = {
            {0x1554U,0xAAU},{0xAA8U,0x55U},{0x1554U,0x80U},
            {0x1554U,0xAAU},{0xAA8U,0x55U},{0x10000U,0x30U},{0U,0xF0U},{0U,0xF0U}};
        CHECK(io.FlashWrites() == expected);
    });
    test("erase waits past selection and polls a sector with an already-blank first word", [] {
        Device io;
        io.TimeStep = 25U;
        io.DelayedEraseReads = 130U;
        const auto sector = MPC561FlashService::GetBlock(1U);
        std::fill_n(io.Memory.begin() + sector.Address + 4U, sector.Length - 4U, 0U);
        Kernel::SHA256 hash;
        MPC561FlashService service(io, hash);
        Messages messages;
        std::uint8_t block = 1U;
        CHECK(service.HandleRoutineControl(1U, 0xFF01U, &block, 1U, Capture(messages)));
        service.Service(); // Send erase command.
        for (unsigned i = 0; i < 3U; ++i) service.Service();
        CHECK(io.EraseStatusReads == 0U && service.FlashBusy());
        service.Service(); // Erase still active after one bounded poll batch.
        CHECK(io.EraseStatusReads == 128U && service.FlashBusy());
        CHECK(io.Memory[sector.Address + 4U] == 0U);
        Drain(service);
        CHECK(service.Ready() && messages.back().back() == 2U && io.Erases == 1U);
        io.CheckRestored();
    });
    for (unsigned failure = 0; failure < 3U; ++failure)
        test(failure == 0U ? "erase DQ5 error" : failure == 1U ? "erase timeout" : "partial erase verification", [failure] {
            Device io; io.EraseError = failure == 0U; io.EraseTimeout = failure == 1U; io.PartialErase = failure == 2U;
            std::fill_n(io.Memory.begin(),0x2000U,0U); Kernel::SHA256 hash; MPC561FlashService service(io,hash);
            Messages messages; std::uint8_t block = 0;
            service.HandleRoutineControl(1U,0xFF01U,&block,1U,Capture(messages)); Drain(service);
            CHECK(messages.back().back() == 3U); io.CheckRestored();
        });
    test("erase and program queues preserve request order", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); std::uint8_t block = 0U;
        Messages messages; Bytes data(4U,0x12U); bool complete = false;
        service.HandleRoutineControl(1U,0xFF01U,&block,1U,Capture(messages));
        CHECK(service.QueueWrite(0U,data.data(),4U,[&](bool ok) { complete=ok; })); Drain(service);
        CHECK(complete && io.Read32(0U) == 0x12121212U && io.Erases == 1U); io.CheckRestored();
    });
    test("inventory reports 46 sectors and independent known SHA-256", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); Messages messages;
        service.HandleRoutineControl(1U,0xFF00U,nullptr,0U,Capture(messages)); Drain(service);
        Messages records; for (const auto& m : messages) if (m[0] == 0x71U) records.push_back(m);
        CHECK(records.size() == 46U);
        const std::string expected = "7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f";
        const char digits[] = "0123456789abcdef"; std::string digest;
        for (unsigned i=14; i<46; ++i) { digest+=digits[records[0][i]>>4]; digest+=digits[records[0][i]&15]; }
        CHECK(digest == expected);
        for (unsigned i=0; i<46; ++i) CHECK(records[i][4] == 46U && records[i][5] == i);
        CHECK(io.Programs == 0U && io.Erases == 0U); io.CheckRestored();
    });
    test("direct hashing caches all sectors and a repeat inventory performs no flash reads", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        const auto first = Inventory(service);
        CHECK(io.FlashByteReads == 0U);
        for (unsigned i = 0; i < service.BlockCount; ++i)
            CHECK(io.HashReads[i] == service.GetBlock(i).Length / service.HashBytesPerService);
        unsigned counts[service.BlockCount]; std::copy_n(io.HashReads,service.BlockCount,counts);
        CHECK(Inventory(service) == first);
        CHECK(std::equal(counts,counts+service.BlockCount,io.HashReads));
    });
    test("idle background hashing fills the cache without marking the service busy", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        for (unsigned i = 0; i < service.FlashSize / service.HashBytesPerService; ++i)
        { CHECK(service.Ready()); service.Service(); }
        unsigned counts[service.BlockCount]; std::copy_n(io.HashReads,service.BlockCount,counts);
        Inventory(service);
        CHECK(std::equal(counts,counts+service.BlockCount,io.HashReads));
        CHECK(io.FlashByteReads == 0U);
    });
    test("program spanning sectors invalidates only the affected cached hashes", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash); const auto first = Inventory(service);
        std::fill_n(io.HashReads,service.BlockCount,0U);
        Bytes data(8U,0U); bool done = false;
        CHECK(service.QueueWrite(0x1FFCU,data.data(),data.size(),[&](bool ok) { CHECK(ok); done = true; }));
        Drain(service); CHECK(done);
        const auto after = Inventory(service);
        for (unsigned i = 0; i < service.BlockCount; ++i)
        {
            CHECK(io.HashReads[i] == (i < 2U ? 32U : 0U));
            if (i < 2U) { CHECK(after[i] != first[i]); CheckDigest(after[i],io,i); }
            else CHECK(after[i] == first[i]);
        }
    });
    test("erase invalidates its sector and preserves all other cached hashes", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        const auto block = service.GetBlock(9U);
        std::fill_n(io.Memory.begin()+block.Address,block.Length,0U);
        const auto first = Inventory(service); std::fill_n(io.HashReads,service.BlockCount,0U);
        Messages messages; const std::uint8_t id = 9U;
        CHECK(service.HandleRoutineControl(1U,0xFF01U,&id,1U,Capture(messages))); Drain(service);
        CHECK(io.Erases == 1U);
        const auto after = Inventory(service);
        for (unsigned i = 0; i < service.BlockCount; ++i)
        {
            CHECK(io.HashReads[i] == (i == id ? block.Length / service.HashBytesPerService : 0U));
            if (i == id) { CHECK(after[i] != first[i]); CheckDigest(after[i],io,i); }
            else CHECK(after[i] == first[i]);
        }
    });
    test("writes cancel partially computed background hashes before resuming", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        for (unsigned i = 0; i < 16U; ++i) service.Service();
        Bytes data(4U,0U); bool done = false;
        CHECK(service.QueueWrite(0U,data.data(),data.size(),[&](bool ok) { CHECK(ok); done = true; }));
        Drain(service); CHECK(done);
        const auto records = Inventory(service); CheckDigest(records[0],io,0U);
        CHECK(io.HashReads[0] == 48U);
    });
    test("chunked sector rewrite hashes once after completion, never between chunks", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Inventory(service); std::fill_n(io.HashReads,service.BlockCount,0U);
        Messages messages; const std::uint8_t id = 0;
        CHECK(service.HandleRoutineControl(1,0xFF01,&id,1,Capture(messages))); Drain(service);
        for (unsigned i = 0; i < 100U; ++i) service.Service();
        CHECK(io.HashReads[0] == 0U); // Do not hash the freshly erased sector.
        Bytes bytes(4096U,0x12U);
        for (unsigned chunk = 0; chunk < 2U; ++chunk)
        {
            bool done = false;
            CHECK(service.QueueWrite(chunk*4096U,bytes.data(),bytes.size(),[&](bool ok) { CHECK(ok); done=true; }));
            Drain(service); CHECK(done);
            CHECK(io.HashReads[0] == 0U);
            if (chunk == 0U)
            {
                for (unsigned i = 0; i < 100U; ++i) service.Service();
                CHECK(io.HashReads[0] == 0U);
            }
        }
        for (unsigned i = 0; i < 32U; ++i) service.Service();
        CHECK(io.HashReads[0] == 32U);
        const auto records = Inventory(service); CheckDigest(records[0],io,0U);
        CHECK(io.HashReads[0] == 32U);
    });
    test("completed sector hashing advances between queued chunks of the next sector", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Inventory(service); std::fill_n(io.HashReads,service.BlockCount,0U);
        Bytes bytes(4096U,0x12U);
        for (unsigned chunk = 0; chunk < 2U; ++chunk)
        {
            CHECK(service.QueueWrite(chunk*4096U,bytes.data(),bytes.size(),[](bool ok) { CHECK(ok); }));
            Drain(service);
        }
        unsigned completed = 0;
        for (unsigned chunk = 0; chunk < 2U; ++chunk)
            CHECK(service.QueueWrite(8192U+chunk*4096U,bytes.data(),bytes.size(),[&](bool ok) { CHECK(ok); ++completed; }));
        service.Service(); // Hash sector zero before starting the next flash operation.
        CHECK(service.FlashBusy() && io.HashReads[0] == 1U && completed == 0U);
        while (service.FlashBusy()) service.Service();
        CHECK(completed == 1U && io.HashReads[0] == 1U);
        service.Service();
        CHECK(service.FlashBusy() && io.HashReads[0] == 2U && completed == 1U);
        CHECK(io.HashReads[1] == 0U);
        Drain(service); CHECK(completed == 2U);
        for (unsigned i = 0; i < 64U; ++i) service.Service();
        CHECK(io.HashReads[0] == 32U && io.HashReads[1] == 32U);
        const auto records = Inventory(service);
        CheckDigest(records[0],io,0U); CheckDigest(records[1],io,1U);
        CHECK(io.HashReads[0] == 32U && io.HashReads[1] == 32U);
    });
    test("queued overlapping writes prevent premature hashing of a completed rewrite", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Inventory(service); std::fill_n(io.HashReads,service.BlockCount,0U);
        Bytes bytes(4096U,0xFFU); unsigned completed = 0;
        for (unsigned chunk = 0; chunk < 2U; ++chunk)
            CHECK(service.QueueWrite(chunk*4096U,bytes.data(),bytes.size(),[&](bool ok) { CHECK(ok); ++completed; }));
        while (completed == 0U) service.Service();
        bytes.assign(4096U,0U);
        CHECK(service.QueueWrite(0U,bytes.data(),bytes.size(),[&](bool ok) { CHECK(ok); ++completed; }));
        while (completed < 3U) { service.Service(); CHECK(io.HashReads[0] == 0U); }
        for (unsigned i = 0; i < 32U; ++i) service.Service();
        const auto records = Inventory(service); CheckDigest(records[0],io,0U);
        CHECK(io.HashReads[0] == 32U);
    });
    test("noncontiguous partial writes stay deferred until explicit verification", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService service(io,hash);
        Inventory(service); std::fill_n(io.HashReads,service.BlockCount,0U);
        Bytes bytes(4U,0U);
        for (unsigned address : {4096U,0U,8188U})
        {
            CHECK(service.QueueWrite(address,bytes.data(),bytes.size(),[](bool ok) { CHECK(ok); })); Drain(service);
            for (unsigned i = 0; i < 100U; ++i) service.Service();
            CHECK(io.HashReads[0] == 0U);
        }
        const auto records = Inventory(service); CheckDigest(records[0],io,0U);
        CHECK(io.HashReads[0] == 32U);
    });
    test("programming session acknowledges before calling bootloader reentry and rejects busy flash", [] {
        Communication communication; bool busy = false; unsigned exits = 0;
        E78::UDSService uds(communication,nullptr,0U,nullptr,0U,{},[&] {
            CHECK(communication.Replies.back() == Bytes({0x50})); ++exits;
        },{},[&] { return busy; });
        communication.Request({0x10}); CHECK(communication.Replies.back() == Bytes({0x7F,0x10,0x13}));
        communication.Request({0x10,1}); CHECK(communication.Replies.back() == Bytes({0x7F,0x10,0x12}));
        busy = true; communication.Request({0x10,2});
        CHECK(communication.Replies.back() == Bytes({0x7F,0x10,0x21})); CHECK(exits == 0U);
        busy = false; communication.Request({0x10,2}); CHECK(exits == 1U);
    });
    test("soft reset rejects busy flash and accepts the command only once", [] {
        Communication communication;
        E78::UDSService uds(communication, nullptr, 0U, nullptr, 0U, {}, {});
        bool busy = true;
        unsigned accepted = 0;
        uds.SetResetHandler([&] {
            if (busy) return false;
            ++accepted;
            return true;
        });
        communication.Request({0x11}); CHECK(communication.Replies.back() == Bytes({0x7F,0x11,0x13}));
        communication.Request({0x11,1}); CHECK(communication.Replies.back() == Bytes({0x7F,0x11,0x12}));
        communication.Request({0x11,3}); CHECK(communication.Replies.back() == Bytes({0x7F,0x11,0x21}));
        CHECK(accepted == 0U);
        busy = false;
        communication.Request({0x11,3});
        communication.Request({0x11,3});
        CHECK(accepted == 1U);
    });
    test("bootloader reentry waits for queued download completion", [] {
        Communication communication; E78::UDSFlashWriteCompletion completion;
        const E78::UDSMemoryRegion write = {0U,MPC561FlashService::FlashSize,true};
        unsigned exits = 0;
        E78::UDSService uds(communication,nullptr,0U,&write,1U,
            [&](auto,auto,auto,E78::UDSFlashWriteCompletion done) { completion = done; return true; },
            [&] { ++exits; });
        communication.Request({0x34,0,0x44,0,0,0x10,0,0,0,0,4});
        communication.Request({0x36,1,1,2,3,4});
        communication.Request({0x10,2});
        CHECK(communication.Replies.back() == Bytes({0x7F,0x10,0x21})); CHECK(exits == 0U);
        CHECK(bool(completion)); completion(true);
        communication.Request({0x10,2}); CHECK(exits == 1U);
    });
    test("UDS four-byte download, duplicate ACK, and transfer-exit barrier", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService flash(io,hash); Communication communication;
        const E78::UDSMemoryRegion write = {0U,MPC561FlashService::FlashSize,true};
        E78::UDSService uds(communication,nullptr,0U,&write,1U,
            [&](auto address, auto data, auto length, auto completion) {
                return flash.QueueWrite(address,data,length,completion);
            }, {}, {}, [&] { return flash.FlashBusy(); });
        communication.Request({0x34,0,0x44,0,0,0x10,0,0,0,0,4});
        CHECK(communication.Replies.back()[0] == 0x74U);
        communication.Request({0x36,1,0x12,0x34,0x56,0x78});
        CHECK(communication.Replies.back() == Bytes({0x76,1}));
        communication.Request({0x36,1,0x12,0x34,0x56,0x78});
        communication.Request({0x37}); CHECK(communication.Replies.back() == Bytes({0x7F,0x37,0x21}));
        Drain(flash); CHECK(io.Programs == 1U);
        communication.Request({0x37}); CHECK(communication.Replies.back() == Bytes({0x77}));
    });
    test("UDS compressed download supports a four-byte word", [] {
        Device io; Kernel::SHA256 hash; MPC561FlashService flash(io,hash); Communication communication;
        const E78::UDSMemoryRegion write = {0U,MPC561FlashService::FlashSize,true};
        E78::UDSService uds(communication,nullptr,0U,&write,1U,
            [&](auto address, auto data, auto length, auto completion) {
                return flash.QueueWrite(address,data,length,completion);
            }, {});
        communication.Request({0x34,0x10,0x44,0,0,0x10,0,0,0,0,4});
        CHECK(communication.Replies.back()[0] == 0x74U);
        communication.Request({0x36,1,0,4,0x40,1,2,3,4});
        CHECK(communication.Replies.back() == Bytes({0x76,1}));
        Drain(flash);
        communication.Request({0x37}); CHECK(communication.Replies.back() == Bytes({0x77}));
        CHECK(io.Read32(0x1000U) == 0x01020304U);
    });
    test("UDS reports a failed physical write at transfer exit", [] {
        Device io; io.ProgramTimeout = true; Kernel::SHA256 hash; MPC561FlashService flash(io,hash); Communication communication;
        const E78::UDSMemoryRegion write = {0U,MPC561FlashService::FlashSize,true};
        E78::UDSService uds(communication,nullptr,0U,&write,1U,
            [&](auto address, auto data, auto length, auto completion) {
                return flash.QueueWrite(address,data,length,completion);
            }, {});
        communication.Request({0x34,0,0x44,0,0,0x10,0,0,0,0,4});
        communication.Request({0x36,1,1,2,3,4}); Drain(flash,2000U);
        communication.Request({0x37}); CHECK(communication.Replies.back() == Bytes({0x7F,0x37,0x72}));
        io.CheckRestored();
    });
    test("UDS blocks memory and upload reads during flash command mode", [] {
        Communication communication; bool busy = true;
        E78::UDSService uds(communication,nullptr,0U,nullptr,0U,{}, {}, {}, [&] { return busy; });
        communication.Request({0x23,0x11,0,4});
        CHECK(communication.Replies.back() == Bytes({0x7F,0x23,0x21}));
        communication.Request({0x35,0,0x11,0,4});
        CHECK(communication.Replies.back() == Bytes({0x7F,0x35,0x21}));
        busy = false; communication.Request({0x35,0,0x11,0,4});
        CHECK(communication.Replies.back()[0] == 0x75U);
        busy = true; communication.Request({0x36,1});
        CHECK(communication.Replies.back() == Bytes({0x7F,0x36,0x21}));
    });
    std::cout << passed << " tests passed\n";
}
