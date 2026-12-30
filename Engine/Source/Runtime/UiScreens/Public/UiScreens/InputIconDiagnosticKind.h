#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 아이콘 자료 진단 종류다(InputIconSet::Diagnose — Docs/Design/UiToolkit 51.7절 UG3a 1항).
enum class InputIconDiagnosticKind : uint8 {
    // 그림이 비어 있는 항목(쓰이지 않는다 — UE는 저장 때 지운다).
    MissingImage,
    // 읽지 못하는 key 이름(그 항목은 맞지 않는다).
    UnknownKey,
    // 그림 있는 앞 항목과 같은 key, 또는 묶음 안에서 두 번 나온 key(뒤 것은 쓰이지 않는다).
    DuplicateKey,
    // 그림 있는 앞 묶음과 같은 key 묶음(순서 무관 — 뒤 묶음은 쓰이지 않는다).
    DuplicateKeySet,
    // 원소가 둘 미만인 key 묶음(쓰이지 않는다 — UE와 같다).
    ShortKeySet,
    // 패드가 아닌 자료의 패드 이름(조회는 보지 않는다).
    GamepadNameOnNonGamepad
};

} // namespace rocks::ui
