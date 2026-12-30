#pragma once

#include <Base/Types.h>

// 하드웨어 키보드의 문자를 Text 이벤트로 넣을 code point로 바꾼다(Docs/Design/TouchInput.ko.md
// 4.2절). 문자는 OS의 KeyCharacterMap이 주고, 이 클래스는 결합 악센트를 다음 문자까지 들고 있는다.
//
// 사용 예(Android 입력 스레드):
//   const uint32 character = 키보드_문자(deviceId, keyCode, metaState);   // KeyCharacterMap.get
//   const uint32 accent = composer.PendingAccent(deviceId);
//   const uint32 composed = accent != 0 ? 합친_문자(accent, character) : 0;   // getDeadChar
//   uint32 text[MaxComposedCharacters];
//   const uint32 count = composer.Accept(deviceId, character, composed, text);
//
// 스레드: 입력 스레드 하나만 쓴다.
namespace rocks::platform::android {

// 키 하나가 만드는 문자 수의 상한이다(합쳐지지 않은 악센트와 문자).
inline constexpr uint32 MaxComposedCharacters = 2;

// character에서 결합 악센트 비트를 뺀 문자다. getDeadChar에 넘길 값이다.
ROCKS_PLATFORMWINDOW_API uint32 BaseCharacter(uint32 character) noexcept;

class ROCKS_PLATFORMWINDOW_API AndroidTextComposer {
public:
    // 그 장치가 들고 있는 악센트다(없으면 0). 다른 장치의 악센트는 0이다.
    uint32 PendingAccent(int32 deviceId) const noexcept;

    // 키 하나의 문자를 받아 넣을 code point를 text에 쓰고 그 수를 돌려준다.
    // - character: KeyCharacterMap.get의 값이다. 0이면(modifier·방향 키) 아무것도 바꾸지 않는다.
    // - composed: 들고 있는 악센트와 합친 문자다. 합쳐지지 않으면 0이다.
    // 제어 문자는 내지 않는다.
    uint32 Accept(int32 deviceId, uint32 character, uint32 composed,
                  uint32 (&text)[MaxComposedCharacters]) noexcept;

    // 들고 있는 악센트를 버린다(포커스를 잃음).
    void Reset() noexcept;

private:
    uint32 accent_ = 0;
    int32 deviceId_ = 0;
};

} // namespace rocks::platform::android
