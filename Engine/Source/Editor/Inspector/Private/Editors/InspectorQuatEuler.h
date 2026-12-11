#pragma once

#include "ValueEditorSupport.h"

#include <Core/Math/Rotator.h>

namespace rocks::editor {

// quaternion 멤버 수와 이름이다(Core quaternion 미러의 x·y·z·w).
inline constexpr uint32 InspectorQuatMemberCount = 4;
inline constexpr StringView InspectorQuatMembers[InspectorQuatMemberCount] = {"x", "y", "z", "w"};

// quaternion 행(handle)의 Euler 회전이다(Docs/Design/RocksStrata 29장 ST6b3a 세부 4 — UE FQuat 행).
// 모든 대상의 quaternion이 같으면 그 회전, 다르면 빈 값(세 성분 "Multiple Values")이다. 오류: 멤버
// 읽기 오류, 숫자가 아닌 멤버 TypeMismatch, 영·비유한 quaternion InvalidArgument.
Result<Optional<Rotator<double>>> ReadInspectorQuatEuler(const FieldHandle& handle,
                                                         Allocator& allocator) noexcept;

} // namespace rocks::editor
