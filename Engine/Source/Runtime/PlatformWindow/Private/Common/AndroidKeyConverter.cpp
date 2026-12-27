#include "AndroidKeyConverter.h"

#include "AndroidInputCodes.h"
#include "AndroidInputMapping.h"

namespace rocks::platform::android {

bool TypesCharacter(int32 metaState) noexcept {
    return (metaState & (MetaAltOn | MetaAltLeftOn)) == 0 || (metaState & MetaAltRightOn) != 0;
}

bool ConvertKey(AndroidTextComposer& composer, const KeyInput& key, KeyEvents& out) noexcept {
    out.count = 0;
    const input::Key mapped = KeyFromEvent(key.code, key.scanCode);
    if (mapped == input::Key::None && key.character == 0) {
        return false;
    }

    const bool down = key.action == KeyActionDown;
    if (!down && key.action != KeyActionUp) {
        return true;
    }

    if (mapped != input::Key::None) {
        out.items[out.count++] = down ? input::InputEvent::KeyDown(mapped, key.repeatCount > 0)
                                      : input::InputEvent::KeyUp(mapped);
    }

    if (down) {
        uint32 text[MaxComposedCharacters];
        const uint32 count = composer.Accept(key.deviceId, key.character, key.composed, text);
        for (uint32 index = 0; index < count; ++index) {
            out.items[out.count++] = input::InputEvent::Text(text[index]);
        }
    }

    return true;
}

} // namespace rocks::platform::android
