#ifndef UDS_SERVICE_H
#define UDS_SERVICE_H

#include "ICommunicationService.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace E78
{
	using UDSSendFunction = std::function<void(const void*, std::size_t)>;
	struct UDSMemoryRegion
	{
		std::uint32_t Address;
		std::uint32_t Length;
		bool RequiresFlashWriter;
	};

	using UDSFlashWriteCompletion = std::function<void(bool successful)>;
	using UDSFlashWriteFunction = std::function<bool(
		std::uint32_t address,
		const std::uint8_t* data,
		std::size_t length,
		UDSFlashWriteCompletion completion)>;
	using UDSExitToBootloaderFunction = std::function<void()>;
	using UDSFlashBusyFunction = std::function<bool()>;
	using UDSRoutineControlFunction = std::function<bool(
		std::uint8_t subFunction,
		std::uint16_t routineIdentifier,
		const std::uint8_t* optionRecord,
		std::size_t optionRecordLength,
		const UDSSendFunction& send)>;

	class UDSService final
	{
	private:
		static constexpr std::size_t MaximumMessageLength = 0x0FFFU;
		// SID + block counter + 4088 bytes. Keeping raw flash payloads on an
		// four-byte boundary satisfies the external flash word programming size.
		static constexpr std::size_t MaximumDownloadMessageLength = 4090U;
		static constexpr std::size_t MaximumLZ4BlockLength = 4096U;
		static constexpr std::uint8_t LZ4DataFormatIdentifier = 0x10U;

		struct TransferState
		{
			std::uint32_t Address = 0U;
			std::uint32_t Size = 0U;
			std::uint32_t BytesTransferred = 0U;
			std::uint8_t DataFormatIdentifier = 0U;
			std::uint8_t NextBlockSequenceCounter = 1U;
			std::uint8_t PreviousBlockSequenceCounter = 0U;
			bool PreviousBlockValid = false;
			bool PreviousBlockComplete = false;
			bool PreviousBlockSuccessful = false;
			bool Active = false;
		};

		EmbeddedIOServices::ICommunicationService& _communication;
		const UDSMemoryRegion* const _readRegions;
		const std::size_t _readRegionCount;
		const UDSMemoryRegion* const _writeRegions;
		const std::size_t _writeRegionCount;
		const UDSFlashWriteFunction _writeFlash;
		const UDSExitToBootloaderFunction _exitToBootloader;
		const UDSRoutineControlFunction _routineControl;
		const UDSFlashBusyFunction _flashBusy;
		EmbeddedIOServices::communication_receive_callback_id_t _callbackId;
		TransferState _download;
		TransferState _upload;
		std::uint8_t _response[MaximumMessageLength] = {};
		std::uint16_t _previousUploadResponseLength = 0U;
		std::uint8_t _lz4Buffer[MaximumLZ4BlockLength] = {};
		std::size_t _pendingDownloadWrites = 0U;
		bool _downloadFailed = false;
		std::function<bool()> _requestReset;
		bool _resetPending = false;

		const UDSMemoryRegion* FindRegion(
			const UDSMemoryRegion* regions,
			std::size_t regionCount,
			std::uint32_t address,
			std::uint32_t length) const;
		std::uint8_t ReadByteOrFF(std::uint64_t address) const;
		bool WriteMemory(
			std::uint32_t address,
			const std::uint8_t* data,
			std::size_t length,
			UDSFlashWriteCompletion completion);
		void SendNegative(
			const UDSSendFunction& send,
			std::uint8_t service,
			std::uint8_t code) const;
		std::size_t HandleRequest(
			UDSSendFunction send,
			const void* data,
			std::size_t length);
		std::size_t HandleReadMemory(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length);
		std::size_t HandleRequestTransfer(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length,
			bool upload);
		std::size_t HandleTransferData(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length);
		std::size_t HandleUploadData(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length);
		std::size_t HandleDownloadData(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length);
		std::size_t HandleTransferExit(
			const UDSSendFunction& send,
			std::size_t length);
		std::size_t HandleRoutineControl(
			const UDSSendFunction& send,
			const std::uint8_t* data,
			std::size_t length);

	public:
		UDSService(
			EmbeddedIOServices::ICommunicationService& communication,
			const UDSMemoryRegion* readRegions,
			std::size_t readRegionCount,
			const UDSMemoryRegion* writeRegions,
			std::size_t writeRegionCount,
			UDSFlashWriteFunction writeFlash,
			UDSExitToBootloaderFunction exitToBootloader,
			UDSRoutineControlFunction routineControl = UDSRoutineControlFunction(),
			UDSFlashBusyFunction flashBusy = UDSFlashBusyFunction());
		~UDSService();

		// Queue the reset response and arrange for reset after CAN completion.
		void SetResetHandler(std::function<bool()> handler) { _requestReset = handler; }

		UDSService(const UDSService&) = delete;
		UDSService& operator=(const UDSService&) = delete;
	};
}

#endif
