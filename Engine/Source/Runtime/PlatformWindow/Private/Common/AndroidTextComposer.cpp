#include "AndroidTextComposer.h"

#include "AndroidInputCodes.h"

namespace rocks::platform::android {

namespace {

constexpr uint32 AndroidFirstPrintable = 0x20;
constexpr uint32 AndroidDeleteCodePoint = 0x7F;

void AppendText(uint32 character, uint32 (&text)[MaxComposedCharacters], uint32& count) noexcept {
    if (character >= AndroidFirstPrintable && character != AndroidDeleteCodePoint) {
        text[count++] = character;
    }
}

} // namespace

uint32 BaseCharacter(uint32 character) noexcept {
    return character & ~CombiningAccentBit;
}

uint32 AndroidTextComposer::PendingAccent(int32 deviceId) const noexcept {
    return deviceId_ == deviceId ? accent_ : 0u;
}

uint32 AndroidTextComposer::Accept(int32 deviceId, uint32 character, uint32 composed,
                                   uint32 (&text)[MaxComposedCharacters]) noexcept {
    if (character == 0) {
        return 0;
    }

    const uint32 pending = PendingAccent(deviceId);
    const uint32 base = BaseCharacter(character);
    accent_ = 0;
    deviceId_ = deviceId;
    uint32 count = 0;
    if (pending != 0 && composed != 0) {
        AppendText(composed, text, count);
        return count;
    }

    if (pending != 0) {
        AppendText(pending, text, count);
    }

    if (character != base) {
        // 새 악센트는 다음 문자를 기다린다.
        accent_ = base;
        return count;
    }

    AppendText(base, text, count);
    return count;
}

void AndroidTextComposer::Reset() noexcept {
    accent_ = 0;
}

} // namespace rocks::platform::android
