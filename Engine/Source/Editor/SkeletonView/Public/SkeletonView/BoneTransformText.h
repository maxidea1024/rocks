#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/TransformRowNumbers.h>
#include <ToolElements/Inputs/TransformRow.h>

namespace rocks::editor {

// 변환 전체를 클립보드 글로 쓴다(Docs/Design/MeshEditor 17.13절 3): "Location=", "Rotation=",
// "Scale="로 시작하는 세 줄이고 그 뒤는 ui::FormatTransformRow의 글이다. out 끝에 덧붙인다. 오류:
// 할당 실패.
//
// 사용 예:
//   String text(allocator);
//   (void)FormatBoneTransform(rows, text);   // "Location=X=1.000 Y=0.000 Z=0.000\nRotation=..."
ROCKS_SKELETONVIEW_API Result<void>
FormatBoneTransform(const TransformRowNumbers (&rows)[ui::TransformRowCount], String& out) noexcept;

// 그 글을 읽는다. 줄의 차례는 상관없다. 오류: 세 줄 가운데 빠지거나 읽지 못한 것이 있음
// InvalidArgument(rows는 그대로다).
ROCKS_SKELETONVIEW_API Result<void>
ParseBoneTransform(StringView text, TransformRowNumbers (&rows)[ui::TransformRowCount]) noexcept;

// 행 하나를 ui::FormatTransformRow의 글로 쓴다. out 끝에 덧붙인다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void> FormatBoneTransformRow(ui::TransformRow row,
                                                           const TransformRowNumbers& numbers,
                                                           String& out) noexcept;

// 그 글을 읽는다. 오류: 읽지 못함 InvalidArgument(numbers는 그대로다).
ROCKS_SKELETONVIEW_API Result<void> ParseBoneTransformRow(ui::TransformRow row, StringView text,
                                                          TransformRowNumbers& numbers) noexcept;

} // namespace rocks::editor
