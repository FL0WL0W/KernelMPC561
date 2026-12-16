#pragma once

#include "SHA256.h"
#include "UDSService.h"

namespace E38
{
    // All flash and controller accesses go through this interface so the
    // command protocol can also be exercised against a host-side device model.
    class MPC561FlashIO
    {
    public:
        virtual ~MPC561FlashIO() = default;
        virtual std::uint32_t Read32(std::uint32_t address) = 0;
        virtual void Write32(std::uint32_t address, std::uint32_t value) = 0;
        virtual std::uint8_t Read8(std::uint32_t address) = 0;
        // Array-read mapping; address zero is valid on the ECU. Used only
        // outside flash command mode, for a bounded SHA-256 input span.
        virtual const volatile std::uint8_t* ReadPointer(std::uint32_t address) = 0;
        virtual void Write8(std::uint32_t address, std::uint8_t value) = 0;
        virtual void Synchronize() = 0;
        virtual std::uint32_t ReadTimebase() = 0;
    };

    class MPC561FlashHardware final : public MPC561FlashIO
    {
    public:
        std::uint32_t Read32(std::uint32_t address) override;
        void Write32(std::uint32_t address, std::uint32_t value) override;
        std::uint8_t Read8(std::uint32_t address) override;
        const volatile std::uint8_t* ReadPointer(std::uint32_t address) override;
        void Write8(std::uint32_t address, std::uint8_t value) override;
        void Synchronize() override;
        std::uint32_t ReadTimebase() override;
    };

    class MPC561FlashService final
    {
    public:
        static constexpr std::uint32_t FlashSize = 0x00200000U;
        static constexpr std::uint8_t BlockCount = 46U;
        static constexpr std::size_t MaximumWriteLength = 4096U;
        static constexpr std::size_t ProgramQueueSlots = 17U;
        static constexpr std::size_t HashBytesPerService = 256U;
        struct Block { std::uint32_t Address; std::uint32_t Length; };

        MPC561FlashService(MPC561FlashIO& io, Kernel::SHA256& hash) : _io(io), _hash(hash) {}
        static Block GetBlock(std::uint8_t index);
        bool Probe();
        bool QueueWrite(std::uint32_t address, const std::uint8_t* data,
                        std::size_t length, E78::UDSFlashWriteCompletion completion);
        bool HandleRoutineControl(std::uint8_t subFunction, std::uint16_t identifier,
                                  const std::uint8_t* options, std::size_t length,
                                  const E78::UDSSendFunction& send);
        void Service();
        bool FlashBusy() const { return _commandMode; }
        bool Ready() const;
        bool Idle() const;

    private:
        enum class Operation { Idle, Program, Erase, VerifyErase };
        enum class HashStatus : std::uint8_t { NeedsHash, AwaitingRewrite, Valid };
        struct ProgramRequest
        {
            std::uint32_t Address = 0;
            std::size_t Length = 0;
            std::uint32_t Sequence = 0;
            std::uint8_t Data[MaximumWriteLength] = {};
            E78::UDSFlashWriteCompletion Completion;
        };
        struct EraseRequest
        {
            std::uint8_t Block = 0;
            std::uint32_t Sequence = 0;
            E78::UDSSendFunction Send;
        };

        MPC561FlashIO& _io;
        ProgramRequest _programs[ProgramQueueSlots];
        EraseRequest _erases[BlockCount];
        std::size_t _programHead = 0, _programCount = 0;
        std::size_t _eraseHead = 0, _eraseCount = 0;
        std::uint32_t _nextSequence = 0;
        Operation _operation = Operation::Idle;
        std::uint32_t _savedBR0 = 0;
        std::uint8_t _savedGPIO = 0;
        bool _commandMode = false, _probed = false, _supported = false;
        bool _failed = false, _wordPending = false, _unlockBypass = false;
        std::uint32_t _word = 0, _pollsRemaining = 0, _eraseStarted = 0;
        std::size_t _offset = 0, _statusCalls = 0;
        bool _inventory = false;
        std::uint8_t _inventoryBlock = 0;
        std::uint8_t _hashCache[BlockCount][32] = {};
        HashStatus _hashStatus[BlockCount] = {};
        std::uint32_t _rewriteThrough[BlockCount] = {};
        bool _hashActive = false;
        std::uint8_t _hashBlock = 0;
        std::uint32_t _hashOffset = 0;
        Kernel::SHA256& _hash;
        E78::UDSSendFunction _inventorySend;

        void EnableWrites();
        void RestoreReadMode();
        void Unlock(std::uint32_t command);
        void Finish(bool successful);
        void FailQueued();
        void ServiceProgram();
        void ServiceErase();
        void ServiceInventory();
        void StartHash(std::uint8_t block);
        void ServiceHash();
        void ServiceBackgroundHash();
        void InvalidateHashes(std::uint32_t address, std::uint32_t length, bool resetProgress = false);
        void CompleteWrite(std::uint32_t address, std::uint32_t length);
        bool BlockHasPendingWrites(std::uint8_t index) const;
        static void Negative(const E78::UDSSendFunction& send, std::uint8_t code);
        static void EraseStatus(const EraseRequest& request, std::uint8_t status);
    };
}
