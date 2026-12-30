#pragma once

#include <ToolElements/Curves/CurveKeyRef.h>

namespace rocks::ui {

// 곡선 화면의 한 지점에서 찾은 것이다(CurveView::HitTest).
struct CurveHit {
    // None이면 아무것도 없다.
    CurveId curve = CurveId::None;
    // 키나 접선 손잡이 위면 그 키다. 곡선 선 위면 유효하지 않은 핸들이다.
    CurveKeyHandle key;
    // 키 위면 Key, 접선 손잡이 위면 그쪽이다.
    CurveKeyPart part = CurveKeyPart::Key;

    // 고르고 끌 수 있는 자리(키나 접선 손잡이)인지다.
    bool IsKey() const noexcept {
        return key.IsValid();
    }

    friend constexpr bool operator==(const CurveHit&, const CurveHit&) noexcept = default;
};

} // namespace rocks::ui
