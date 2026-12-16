#include "MPC561FlashService.h"

#include <utility>

namespace
{
    constexpr std::uint32_t BR0 = 0x002FC100U;
    constexpr std::uint32_t GPIO = 0x002FC028U;
#if defined(ECU_E67)
    // SGPIOC4 and SGPIOC5 are outputs in the E67 bootloader.
    constexpr std::uint8_t FlashWriteGPIOMask = 0x0CU;
#else
    constexpr std::uint8_t FlashWriteGPIOMask = 0x08U;
#endif
    constexpr std::uint32_t ProgramPollLimit = 100000U;
    constexpr std::uint32_t ErasePollLimit = 5000000U;
    constexpr std::uint32_t DQ5 = 0x20U;
    constexpr std::uint32_t DQ6 = 0x40U;
    // Allow 100 us for the device's 80 us sector-selection window.
    constexpr std::uint32_t EraseSelectionTicks = (MPC561_TIMEBASE_HZ + 9999ULL) / 10000ULL;

    std::uint32_t BigEndian32(const std::uint8_t* p)
    {
        return (std::uint32_t(p[0]) << 24U) | (std::uint32_t(p[1]) << 16U) |
               (std::uint32_t(p[2]) << 8U) | p[3];
    }

    void Put32(std::uint8_t* p, std::uint32_t value)
    {
        for (unsigned i = 0; i < 4; ++i)
            p[i] = static_cast<std::uint8_t>(value >> (24U - 8U * i));
    }
}

namespace E38
{
    MPC561FlashService::Block MPC561FlashService::GetBlock(std::uint8_t index)
    {
        // AM29BDD160G: eight 8 KiB sectors at each end, thirty 64 KiB sectors.
        if (index < 8U) return {std::uint32_t(index) * 0x2000U, 0x2000U};
        if (index < 38U) return {0x10000U + (index - 8U) * 0x10000U, 0x10000U};
        if (index < BlockCount) return {0x1F0000U + (index - 38U) * 0x2000U, 0x2000U};
        return {0U, 0U};
    }

    bool MPC561FlashService::Ready() const
    {
        return !_failed && Idle();
    }

    bool MPC561FlashService::Idle() const
    {
        return !_inventory && _operation == Operation::Idle &&
               _programCount == 0U && _eraseCount == 0U;
    }

    void MPC561FlashService::EnableWrites()
    {
        _savedBR0 = _io.Read32(BR0);
        _savedGPIO = _io.Read8(GPIO);
        _commandMode = true;
        _io.Write32(BR0, _savedBR0 & ~0x100U);
        _io.Write8(GPIO, static_cast<std::uint8_t>(_savedGPIO | FlashWriteGPIOMask));
        _io.Synchronize();
    }

    void MPC561FlashService::RestoreReadMode()
    {
        if (!_commandMode) return;
        if (_unlockBypass)
        {
            // F0 alone does not exit unlock-bypass mode.
            _io.Write32(0U, 0x90U);
            _io.Write32(0U, 0x00U);
            _io.Synchronize();
            _unlockBypass = false;
        }
        _io.Write32(0U, 0xF0U);
        _io.Synchronize();
        _io.Write32(BR0, _savedBR0);
        _io.Write8(GPIO, _savedGPIO);
        _io.Synchronize();
        _commandMode = false;
    }

    void MPC561FlashService::Unlock(std::uint32_t command)
    {
        _io.Write32(0x1554U, 0xAAU);
        _io.Write32(0x0AA8U, 0x55U);
        _io.Write32(0x1554U, command);
        _io.Synchronize();
    }

    bool MPC561FlashService::Probe()
    {
        if (_commandMode) return false;
        if (_probed) return _supported;
        EnableWrites();
        Unlock(0x90U);
        const auto manufacturer = _io.Read32(0U) & 0xFFFFU;
        const auto device = _io.Read32(4U) & 0xFFFFU;
        const auto extended = _io.Read32(0x38U) & 0xFFU;
        const auto boot = _io.Read32(0x3CU) & 0xFFU;
        RestoreReadMode();
        _supported = manufacturer == 1U && device == 0x7EU &&
                     extended == 8U && boot <= 1U;
        _probed = true;
        return _supported;
    }

    bool MPC561FlashService::QueueWrite(std::uint32_t address, const std::uint8_t* data,
                                       std::size_t length, E78::UDSFlashWriteCompletion completion)
    {
        if (_failed || _inventory || _programCount == ProgramQueueSlots || !data || !completion ||
            length == 0U || length > MaximumWriteLength || (address & 3U) || (length & 3U) ||
            address >= FlashSize || length > FlashSize - address)
            return false;
        auto& request = _programs[(_programHead + _programCount) % ProgramQueueSlots];
        request.Address = address;
        request.Length = length;
        request.Sequence = _nextSequence++;
        for (std::size_t i = 0; i < length; ++i) request.Data[i] = data[i];
        request.Completion = std::move(completion);
        ++_programCount;
        InvalidateHashes(address, static_cast<std::uint32_t>(length));
        return true;
    }

    void MPC561FlashService::Negative(const E78::UDSSendFunction& send, std::uint8_t code)
    {
        const std::uint8_t response[] = {0x7FU, 0x31U, code};
        send(response, sizeof(response));
    }

    void MPC561FlashService::EraseStatus(const EraseRequest& request, std::uint8_t status)
    {
        const std::uint8_t response[] = {0x71U, 1U, 0xFFU, 1U, request.Block, status};
        request.Send(response, sizeof(response));
    }

    bool MPC561FlashService::HandleRoutineControl(std::uint8_t subFunction, std::uint16_t identifier,
                                                 const std::uint8_t* options, std::size_t length,
                                                 const E78::UDSSendFunction& send)
    {
        if (identifier != 0xFF00U && identifier != 0xFF01U) return false;
        if (!send) return false;
        if (subFunction != 1U) { Negative(send, 0x12U); return true; }
        if (_failed) { Negative(send, 0x72U); return true; }
        if (identifier == 0xFF00U)
        {
            if (length != 0U) { Negative(send, 0x13U); return true; }
            if (!Ready()) { Negative(send, 0x21U); return true; }
            _inventory = true;
            _inventoryBlock = 0;
            // Explicit inventory also verifies partial writes and erase-only
            // operations, which are intentionally deferred in the background.
            for (auto& status : _hashStatus)
                if (status == HashStatus::AwaitingRewrite) status = HashStatus::NeedsHash;
            _inventorySend = send;
            _statusCalls = 0;
            Negative(send, 0x78U);
            return true;
        }
        if (!options || length != 1U) { Negative(send, 0x13U); return true; }
        if (options[0] >= BlockCount) { Negative(send, 0x31U); return true; }
        if (_inventory) { Negative(send, 0x21U); return true; }
        for (std::size_t i = 0; i < _eraseCount; ++i)
        {
            const auto& existing = _erases[(_eraseHead + i) % BlockCount];
            if (existing.Block != options[0]) continue;
            EraseRequest reply = existing;
            reply.Send = send;
            EraseStatus(reply, i == 0U && (_operation == Operation::Erase ||
                        _operation == Operation::VerifyErase) ? 1U : 0U);
            return true;
        }
        if (_eraseCount == BlockCount) { Negative(send, 0x21U); return true; }
        auto& request = _erases[(_eraseHead + _eraseCount) % BlockCount];
        request.Block = options[0];
        request.Sequence = _nextSequence++;
        request.Send = send;
        ++_eraseCount;
        const auto block = GetBlock(request.Block);
        InvalidateHashes(block.Address, block.Length, true);
        EraseStatus(request, 0U);
        return true;
    }

    void MPC561FlashService::FailQueued()
    {
        _failed = true;
        while (_programCount)
        {
            auto completion = std::move(_programs[_programHead].Completion);
            _programHead = (_programHead + 1U) % ProgramQueueSlots;
            --_programCount;
            completion(false);
        }
        while (_eraseCount)
        {
            auto request = std::move(_erases[_eraseHead]);
            _eraseHead = (_eraseHead + 1U) % BlockCount;
            --_eraseCount;
            EraseStatus(request, 3U);
        }
    }

    void MPC561FlashService::Finish(bool successful)
    {
        const auto operation = _operation;
        RestoreReadMode();
        _operation = Operation::Idle;
        _wordPending = false;
        if (!successful) { FailQueued(); return; }
        if (operation == Operation::Program)
        {
            const auto& request = _programs[_programHead];
            CompleteWrite(request.Address, static_cast<std::uint32_t>(request.Length));
            auto completion = std::move(_programs[_programHead].Completion);
            _programHead = (_programHead + 1U) % ProgramQueueSlots;
            --_programCount;
            completion(true);
        }
        else
        {
            auto request = std::move(_erases[_eraseHead]);
            const auto block = GetBlock(request.Block);
            InvalidateHashes(block.Address, block.Length, true);
            _eraseHead = (_eraseHead + 1U) % BlockCount;
            --_eraseCount;
            EraseStatus(request, 2U);
        }
    }

    void MPC561FlashService::ServiceProgram()
    {
        auto& request = _programs[_programHead];
        const auto address = request.Address + static_cast<std::uint32_t>(_offset);
        if (!_wordPending)
        {
            _word = BigEndian32(request.Data + _offset);
            const auto current = _io.Read32(address);
            if ((current & _word) != _word) { Finish(false); return; }
            if (current != _word)
            {
                if (!_unlockBypass)
                {
                    Unlock(0x20U);
                    _unlockBypass = true;
                }
                _io.Write32(0U, 0xA0U);
                _io.Write32(address, _word);
                _io.Synchronize();
                _pollsRemaining = ProgramPollLimit;
                _wordPending = true;
                return;
            }
        }
        if (_wordPending)
        {
            for (unsigned i = 0; i < 64U; ++i)
            {
                if (_io.Read32(address) == _word) { _wordPending = false; break; }
                if (--_pollsRemaining == 0U) { Finish(false); return; }
            }
            if (_wordPending) return;
        }
        _offset += 4U;
        if (_offset == request.Length) Finish(true);
    }

    void MPC561FlashService::ServiceErase()
    {
        const auto& request = _erases[_eraseHead];
        const auto block = GetBlock(request.Block);
        if (_operation == Operation::Erase)
        {
            if (static_cast<std::uint32_t>(_io.ReadTimebase() - _eraseStarted) < EraseSelectionTicks)
                return;

            for (unsigned i = 0; i < 64U; ++i)
            {
                const auto first = _io.Read32(block.Address);
                const auto second = _io.Read32(block.Address);
                if (((first ^ second) & DQ6) != 0U)
                {
                    if ((second & DQ5) == 0U)
                    {
                        if (--_pollsRemaining == 0U) { Finish(false); return; }
                        continue;
                    }

                    // DQ6 can stop toggling just as DQ5 becomes set.
                    const auto checkFirst = _io.Read32(block.Address);
                    const auto checkSecond = _io.Read32(block.Address);
                    if (((checkFirst ^ checkSecond) & DQ6) != 0U)
                    { Finish(false); return; }
                }

                // A stopped toggle also occurs if an erase was rejected.
                // Verify every word in array mode before reporting success.
                _io.Write32(0U, 0xF0U);
                _io.Synchronize();
                _operation = Operation::VerifyErase;
                _offset = 0;
                break;
            }
        }
        if (_operation == Operation::VerifyErase)
        {
            for (unsigned i = 0; i < 256U && _offset < block.Length; ++i, _offset += 4U)
                if (_io.Read32(block.Address + static_cast<std::uint32_t>(_offset)) != 0xFFFFFFFFU)
                { Finish(false); return; }
            if (_offset == block.Length) { Finish(true); return; }
        }
        if (++_statusCalls % 64U == 0U) EraseStatus(request, 1U);
    }

    void MPC561FlashService::InvalidateHashes(std::uint32_t address, std::uint32_t length, bool resetProgress)
    {
        for (std::uint8_t i = 0; i < BlockCount; ++i)
        {
            const auto block = GetBlock(i);
            if (address >= block.Address + block.Length || address + length <= block.Address) continue;
            if (resetProgress || _hashStatus[i] != HashStatus::AwaitingRewrite)
                _rewriteThrough[i] = block.Address;
            _hashStatus[i] = HashStatus::AwaitingRewrite;
            if (_hashActive && _hashBlock == i) _hashActive = false;
        }
    }

    void MPC561FlashService::CompleteWrite(std::uint32_t address, std::uint32_t length)
    {
        const auto end = address + length;
        for (std::uint8_t i = 0; i < BlockCount; ++i)
        {
            const auto block = GetBlock(i);
            if (address >= block.Address + block.Length || end <= block.Address) continue;
            if (address <= _rewriteThrough[i] && end > _rewriteThrough[i])
                _rewriteThrough[i] = end < block.Address + block.Length ? end : block.Address + block.Length;
            if (_rewriteThrough[i] == block.Address + block.Length)
                _hashStatus[i] = HashStatus::NeedsHash;
        }
    }

    bool MPC561FlashService::BlockHasPendingWrites(std::uint8_t index) const
    {
        const auto block = GetBlock(index);
        for (std::size_t i = 0; i < _programCount; ++i)
        {
            const auto& request = _programs[(_programHead + i) % ProgramQueueSlots];
            if (request.Address < block.Address + block.Length &&
                request.Address + request.Length > block.Address) return true;
        }
        for (std::size_t i = 0; i < _eraseCount; ++i)
            if (_erases[(_eraseHead + i) % BlockCount].Block == index) return true;
        return false;
    }

    void MPC561FlashService::StartHash(std::uint8_t block)
    {
        _hashBlock = block;
        _hashOffset = 0;
        _hash.Reset();
        _hashActive = true;
    }

    void MPC561FlashService::ServiceHash()
    {
        const auto block = GetBlock(_hashBlock);
        const auto remaining = block.Length - _hashOffset;
        const auto count = remaining < HashBytesPerService ? remaining : HashBytesPerService;
        _hash.Update(_io.ReadPointer(block.Address + _hashOffset), count);
        _hashOffset += static_cast<std::uint32_t>(count);
        if (_hashOffset == block.Length)
        {
            _hash.Final(_hashCache[_hashBlock]);
            _hashStatus[_hashBlock] = HashStatus::Valid;
            _hashActive = false;
        }
    }

    void MPC561FlashService::ServiceBackgroundHash()
    {
        if (!_hashActive)
        {
            for (std::uint8_t i = 0; i < BlockCount; ++i)
                if (_hashStatus[i] == HashStatus::NeedsHash && !BlockHasPendingWrites(i))
                { StartHash(i); break; }
        }
        if (_hashActive) ServiceHash();
    }

    void MPC561FlashService::ServiceInventory()
    {
        if (_hashStatus[_inventoryBlock] != HashStatus::Valid)
        {
            if (!_hashActive || _hashBlock != _inventoryBlock) StartHash(_inventoryBlock);
            ServiceHash();
            if (++_statusCalls % 32U == 0U) Negative(_inventorySend, 0x78U);
            return;
        }
        const auto block = GetBlock(_inventoryBlock);
        std::uint8_t response[46] = {0x71U, 1U, 0xFFU, 0U, BlockCount, _inventoryBlock};
        Put32(response + 6U, block.Address);
        Put32(response + 10U, block.Length);
        for (std::size_t i = 0; i < 32U; ++i) response[14U + i] = _hashCache[_inventoryBlock][i];
        _inventorySend(response, sizeof(response));
        ++_inventoryBlock;
        if (_inventoryBlock == BlockCount)
        { _inventory = false; _inventorySend = {}; }
    }

    void MPC561FlashService::Service()
    {
        if (_failed) return;
        if (_operation == Operation::Program) { ServiceProgram(); return; }
        if (_operation == Operation::Erase || _operation == Operation::VerifyErase)
        { ServiceErase(); return; }
        // Writes take precedence over background hashing. No array reads
        // occur while the external flash is in command mode.
        if (!_inventory && !_programCount && !_eraseCount)
        { ServiceBackgroundHash(); return; }
        if (!Probe())
        {
            if (_inventory)
            { Negative(_inventorySend, 0x72U); _inventorySend = {}; _inventory = false; }
            FailQueued();
            return;
        }
        if (_inventory) { ServiceInventory(); return; }
        // Pipeline a completed sector's hash with later block transfers.
        // The array is in read mode here; never hash from program/erase status.
        ServiceBackgroundHash();
        const bool eraseNext = _eraseCount && (!_programCount ||
            static_cast<std::int32_t>(_erases[_eraseHead].Sequence -
                                      _programs[_programHead].Sequence) < 0);
        _offset = 0;
        _statusCalls = 0;
        EnableWrites();
        if (eraseNext)
        {
            _operation = Operation::Erase;
            _pollsRemaining = ErasePollLimit;
            EraseStatus(_erases[_eraseHead], 1U);
            Unlock(0x80U);
            _io.Write32(0x1554U, 0xAAU);
            _io.Write32(0x0AA8U, 0x55U);
            _io.Write32(GetBlock(_erases[_eraseHead].Block).Address, 0x30U);
            _io.Synchronize();
            _eraseStarted = _io.ReadTimebase();
        }
        else { _operation = Operation::Program; _wordPending = false; }
    }
}
