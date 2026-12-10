#pragma once

#include "ValueEditorSupport.h"

#include <Core/Math/Color.h>

namespace rocks::editor {

// 색 채널 멤버 수와 이름이다(Core 색 미러의 r·g·b·a).
inline constexpr uint32 InspectorColorChannelCount = 4;
inline constexpr StringView InspectorColorMembers[InspectorColorChannelCount] = {"r", "g", "b",
                                                                                 "a"};

// 읽은 색이다(대상마다 다르면 첫 대상 색과 multiple — 값 칸은 툴팁 "Multiple Values").
struct InspectorShownColor {
    LinearColor color{};
    bool multiple = false;
};

// 색 행 편집 상태다(Docs/Design/RocksStrata 29장 ST6b3a 세부 4 — UE FColorStructCustomization). 값
// 칸 콜백이 함께 쥔다(SharedPtr). kind는 채널 값 종류(Color UInt8 — sRGB 바이트, LinearColor
// Float32 — 선형)다. 선택기가 실시간으로 낸 색은 pending에 두고 닫힐 때 네 채널 SetMembers 한
// 번으로 쓴다(취소는 버린다 — 확인·바깥 누름 닫기는 쓴다, UE와 같다).
//
// 사용 예:
//   edit.Picked(color);   // 선택기 실시간 반영
//   edit.Closed();        // Transaction 하나("Edit {행 이름}")
struct InspectorColorEdit {
    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    // 콜백의 임시 값 allocator다(행 allocator — 행이 콜백보다 오래 산다).
    Allocator* allocator = nullptr;
    Optional<LinearColor> pending{};

    // 선택기 사건들이다(ColorPickerButton 콜백이 부른다).
    void Picked(LinearColor color) noexcept;
    void Cancelled() noexcept;
    void Closed() noexcept;
};

// handle(색 struct 행)의 채널 값 종류다(r 멤버가 없으면 Opaque).
ValueKind InspectorColorChannelKind(const FieldHandle& handle) noexcept;

// handle의 색을 선형으로 읽는다(kind가 UInt8이면 sRGB 바이트를 푼다). 오류: 멤버 읽기 오류, 숫자가
// 아닌 채널 TypeMismatch.
Result<InspectorShownColor> ReadInspectorColor(const FieldHandle& handle, ValueKind kind,
                                               Allocator& allocator) noexcept;

} // namespace rocks::editor
