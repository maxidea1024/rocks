#include <ControlRigTools/ControlRigFunctionPinKey.h>

namespace rocks {

ControlRigFunctionPinKey::ControlRigFunctionPinKey(Guid id) noexcept : text_{'P', '_'} {
    constexpr uint32 DigitsPerHalf = 16;
    const auto write = [](char* out, uint64 bits) noexcept {
        for (uint32 index = 0; index < DigitsPerHalf; ++index) {
            const uint64 digit = (bits >> ((DigitsPerHalf - 1 - index) * 4)) & 0xF;
            out[index] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + (digit - 10));
        }
    };
    write(text_ + 2, id.high);
    write(text_ + 2 + DigitsPerHalf, id.low);
}

} // namespace rocks
