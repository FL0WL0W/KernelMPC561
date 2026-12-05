#ifndef ON20845_007DEVICE_H
#define ON20845_007DEVICE_H

#include "ISPIService.h"

#include <cstddef>
#include <cstdint>

namespace E78
{
	class ON20845_007Device final
	{
	private:
		EmbeddedIOServices::ISPIService& _service;
		std::uint8_t _commandBuffer[2] = {};
		volatile bool _commandPending = false;
		volatile bool _watchdogPending = false;
		bool SendCommand(std::uint8_t first, std::uint8_t second);

	protected:
		std::uint8_t _watchdogBuffer[6];

	public:
		static constexpr std::size_t MaximumTransferLength = 6U;

		explicit ON20845_007Device(EmbeddedIOServices::ISPIService& service,
			std::uint16_t previousWatchdogWord = 0x6A2CU)
			: _service(service),
			  _watchdogBuffer{static_cast<std::uint8_t>(previousWatchdogWord >> 8U),
				static_cast<std::uint8_t>(previousWatchdogWord), 0U, 0U, 0U, 0U} {}

		void ServiceWatchdog();
		void SendOutputConfiguration();
		void SendGroup5Base();
		void SendGroup5Enabled();
		void SendGroup4();
		void SendGroup6(std::uint8_t control);
	};
}

#endif
