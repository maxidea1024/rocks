#pragma once

#include <Core/Hash/TypeHash.h>
#include <Curves/CurveKeyHandleTable.h>

namespace rocks::ui {

// 곡선 화면에 더한 곡선의 번호다(CurveView::AddCurve가 준다). 뗀 곡선의 번호는 다시 쓰지 않는다.
enum class CurveId : uint32 {
    None = 0,
};

// 키에서 고르고 끌 수 있는 자리다(UE ECurvePointType).
enum class CurveKeyPart : uint8 {
    Key,
    // 앞 구간 쪽 접선 손잡이다.
    Arrive,
    // 뒤 구간 쪽 접선 손잡이다.
    Leave,
};

// 곡선 화면에서 고른 자리 하나다(Docs/Design/UiToolkit 53.12.4절 — UE FCurvePointHandle).
struct CurveKeyRef {
    CurveId curve = CurveId::None;
    CurveKeyHandle key;
    CurveKeyPart part = CurveKeyPart::Key;

    friend constexpr bool operator==(const CurveKeyRef&, const CurveKeyRef&) noexcept = default;
};

} // namespace rocks::ui

namespace rocks {

template <>
struct Hash<ui::CurveKeyRef> {
    uint64 operator()(const ui::CurveKeyRef& ref) const noexcept {
        return HashCombine(MixHash((uint64(static_cast<uint32>(ref.curve)) << 32) | ref.key.value),
                           MixHash(static_cast<uint8>(ref.part)));
    }
};

} // namespace rocks
