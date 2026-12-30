#pragma once

#include "ClothBrushStep.h"

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

// 천 칠하기의 단축키 명령이다(Docs/Design/MeshEditor 14.8절 5·6 — UE FMeshPainterCommands,
// FClothPaintToolCommands_Gradient). 스킨 메시 편집기 명령 셋에 들어가 사용자가 키를 바꿀 수 있고,
// 미리보기 viewport가 초점을 가졌을 때만 동작한다(ClothPaintViewportTool이 동작을 잇는다).

// 브러시 명령 하나와 그 걸음이다.
struct ClothBrushCommand {
    Guid id{};
    ClothBrushStep step = ClothBrushStep::RadiusUp;
};

// 브러시 명령 여섯이다.
Span<const ClothBrushCommand> ClothBrushCommands() noexcept;

// 브러시 명령 여섯과 "Apply gradient"를 set에 더한다(이미 있는 것은 건너뛴다). 오류: 명령 셋의
// 오류.
Result<void> DefineClothPaintCommands(ui::CommandSet& set) noexcept;

} // namespace rocks::editor
