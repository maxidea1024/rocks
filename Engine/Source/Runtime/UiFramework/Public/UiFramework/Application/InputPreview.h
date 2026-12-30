#pragma once

#include <Input/InputEvent.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 입력 전처리기가 보는 사건 하나다(Docs/Design/UiToolkit 44.2절 — UE IInputProcessor의 Handle*Event
// 인자). pointer와 key 가운데 하나만 있다. key는 KeyDown·KeyUp뿐이다(Text 사건과 IME 기록은
// 전처리기에 오지 않는다 — 48.4절). 가리키는 사건은 전처리기 호출 동안만 산다.
struct InputPreview {
    const PointerEvent* pointer = nullptr;
    const input::InputEvent* key = nullptr;
    uint32 user = 0;
};

} // namespace rocks::ui
