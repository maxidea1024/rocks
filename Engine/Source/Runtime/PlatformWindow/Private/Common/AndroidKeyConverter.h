#pragma once

#include <Input/InputEvent.h>

#include "AndroidTextComposer.h"

// Android 키 이벤트 하나를 키와 문자 이벤트로 바꾼다(Docs/Design/TouchInput.ko.md 4.2절). NDK·JNI
// 없이 값만 받아 모든 플랫폼에서 시험한다. Android 창이 문자를 JNI로 물어 넘긴다.
namespace rocks::platform::android {

// AKeyEvent에서 꺼낸 값과 OS가 준 문자다.
struct KeyInput {
    int32 deviceId = 0;
    int32 code = 0;
    // AKeyEvent_getScanCode다. 0이면 모른다(화면 키보드·주입한 키).
    int32 scanCode = 0;
    // KeyActionDown·KeyActionUp이다. 그 밖(ACTION_MULTIPLE)은 소비하고 버린다.
    int32 action = 0;
    int32 repeatCount = 0;
    // KeyCharacterMap.get의 값이다(없으면 0). TypesCharacter가 false인 키에는 0을 넣는다.
    uint32 character = 0;
    // 들고 있는 악센트와 합친 문자다(없으면 0 — AndroidTextComposer::Accept).
    uint32 composed = 0;
};

// 키 하나가 만드는 이벤트의 상한이다(키와 문자).
inline constexpr uint32 MaxKeyEvents = 1 + MaxComposedCharacters;

struct KeyEvents {
    input::InputEvent items[MaxKeyEvents];
    uint32 count = 0;
};

// 그 Alt 상태에서 키가 문자를 넣는지다. 왼쪽 Alt는 단축키라 넣지 않는다(Windows와 같다). 오른쪽
// Alt(AltGr)가 함께 눌리면 넣는다.
ROCKS_PLATFORMWINDOW_API bool TypesCharacter(int32 metaState) noexcept;

// 키 하나를 바꿔 out에 쓴다(이전 내용은 버린다). 키를 먼저, 문자를 그 뒤에 넣는다. 소비하면
// true다. false면(키도 문자도 모름 — 볼륨·전원) 아무것도 만들지 않으며 OS가 받는다.
ROCKS_PLATFORMWINDOW_API bool ConvertKey(AndroidTextComposer& composer, const KeyInput& key,
                                         KeyEvents& out) noexcept;

} // namespace rocks::platform::android
