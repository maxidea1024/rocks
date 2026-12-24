#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

class SettingsSectionEditing;
struct ClothPaintSettings;

// 단축키가 브러시를 바꾸는 한 걸음이다(Docs/Design/MeshEditor 14.8절 6 — UE FMeshPainterCommands).
enum class ClothBrushStep : uint8 {
    RadiusUp,
    RadiusDown,
    StrengthUp,
    StrengthDown,
    FalloffUp,
    FalloffDown
};

// 한 걸음 뒤의 값이다. 반지름은 지금 값의 5%, 세기와 감쇠는 0.02씩 바뀐다. 설정 칸의 범위로 자르기
// 전의 값이다.
float ClothBrushStepValue(const ClothPaintSettings& settings, ClothBrushStep step) noexcept;

// 설정의 그 칸을 한 걸음 바꾼다. 칸의 범위로 자르고, 이미 끝 값이면 기록하지 않는다. 걸음 하나가
// 설정 편집 기록의 실행 취소 하나다. 오류: 쓸 층이 없음 PermissionDenied, 값을 읽지 못함 NotReady,
// 편집 명령의 오류.
//
// 사용 예:
//   if (auto stepped = StepClothBrush(allocator, *editing, ClothBrushStep::RadiusUp); !stepped) {
//       /* Warning */
//   }
Result<void> StepClothBrush(Allocator& allocator, SettingsSectionEditing& editing,
                            ClothBrushStep step) noexcept;

} // namespace rocks::editor
