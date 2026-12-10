#pragma once

#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 기본 값 칸 공장이다(Docs/Design/RocksStrata 29장 STD112 — RegisterDefaultValueEditors가
// 등록한다). 대상 값이 다르면(item.undetermined) "Multiple Values" 모양이다(29.4절 3).

// bool: 체크 상자(다르면 미정 상태 — UE SPropertyEditorBool).
Result<SharedPtr<ui::Element>> MakeBoolValue(const InspectorValueArgs& args) noexcept;

// 정수 8종·실수 2종: 숫자 칸(끌기는 끌기 명령 하나 — UE SPropertyEditorNumeric).
Result<SharedPtr<ui::Element>> MakeNumericValue(const InspectorValueArgs& args) noexcept;

// Utf8String·Name: 글자 상자(Enter·초점 잃음에 쓴다, 다르면 빈 글자 + 힌트 — UE
// SPropertyEditorText).
Result<SharedPtr<ui::Element>> MakeTextBoxValue(const InspectorValueArgs& args) noexcept;

// enum: 콤보(숨김 열거자 제외, 표시 이름 — UE SPropertyEditorCombo).
Result<SharedPtr<ui::Element>> MakeEnumValue(const InspectorValueArgs& args) noexcept;

// Text·Guid·AssetId·Digest256: 읽기 전용 글자(Text 편집은 현지화 키 문맥이 필요해 후속 — 29.7절).
Result<SharedPtr<ui::Element>> MakeReadOnlyValue(const InspectorValueArgs& args) noexcept;

} // namespace rocks::editor
