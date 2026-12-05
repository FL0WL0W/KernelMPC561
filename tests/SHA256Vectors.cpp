#include "SHA256.h"

#include <algorithm>
#include <iomanip>
#include <iostream>

int main()
{
    alignas(4) std::uint8_t input[2052];
    for (std::size_t i = 0; i < sizeof(input); ++i) input[i] = (i * 37U + 11U) & 255U;
    for (unsigned offset : {0U,1U,2U,3U})
        for (unsigned length : {0U,1U,3U,4U,55U,56U,63U,64U,65U,119U,120U,127U,128U,129U,255U,256U,257U,1024U,2048U})
            for (unsigned step : {1U,7U,63U,64U,65U,256U,2048U})
            {
                Kernel::SHA256 hash;
                for (unsigned position = 0; position < length;)
                {
                    const auto count = std::min(step,length-position);
                    hash.Update(input+offset+position,count);
                    position += count;
                }
                std::uint8_t digest[32]; hash.Final(digest);
                std::cout << std::dec << offset << ' ' << length << ' ' << step << ' ';
                for (auto byte : digest) std::cout << std::hex << std::setw(2) << std::setfill('0') << unsigned(byte);
                std::cout << '\n';
            }
}
