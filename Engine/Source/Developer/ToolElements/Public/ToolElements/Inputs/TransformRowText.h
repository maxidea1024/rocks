#pragma once

#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/Inputs/TransformRow.h>

namespace rocks::ui {

// 변환 행 값을 클립보드 글자로 쓴다(Docs/Design/UiToolkit 34.3절 — UE FVector::ToString "X=%3.3f
// Y=%3.3f Z=%3.3f", FRotator::ToString "P=%f Y=%f R=%f"). 회전 성분은 Roll·Pitch·Yaw 순서로 받는다.
// 섞인 성분(빈 값)이 있으면 InvalidArgument다. out 끝에 덧붙인다.
//
// 사용 예:
//   String text(allocator);
//   (void)FormatTransformRow(TransformRow::Location, {1.0, 2.0, 3.0}, text); // "X=1.000 Y=2.000
//   Z=3.000"
ROCKS_TOOLELEMENTS_API Result<void>
FormatTransformRow(TransformRow row, const Optional<double> (&values)[TransformComponentCount],
                   String& out) noexcept;

// 클립보드 글자를 읽는다(UE InitFromString — 키("X="·"P=" 등)는 순서와 무관하게 찾고 셋 다
// 있어야 한다). 키가 빠지거나 숫자가 아니면 InvalidArgument다. 회전은 Roll·Pitch·Yaw 순서로
// 돌려준다.
ROCKS_TOOLELEMENTS_API Result<void>
ParseTransformRow(TransformRow row, StringView text,
                  double (&values)[TransformComponentCount]) noexcept;

} // namespace rocks::ui
