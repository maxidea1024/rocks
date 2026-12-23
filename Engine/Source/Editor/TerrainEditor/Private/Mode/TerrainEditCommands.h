#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

namespace ui {

class CommandSet;

} // namespace ui

// 지형 편집 모드의 명령이다(Docs/Design/Terrain 7.9.4절 — UE FLandscapeEditorCommands). 사용자가
// 고친 단축키가 이 id로 저장되므로 값을 바꾸지 않는다.
inline constexpr StringView TerrainEditCommandSetName = "TerrainEditor";
inline constexpr uint64 TerrainEditCommandDomain = 0x5445525241494e45ull;
inline constexpr Guid TerrainPreviousToolCommand{TerrainEditCommandDomain, 1};
inline constexpr Guid TerrainNextToolCommand{TerrainEditCommandDomain, 2};
inline constexpr Guid TerrainDecreaseBrushSizeCommand{TerrainEditCommandDomain, 3};
inline constexpr Guid TerrainIncreaseBrushSizeCommand{TerrainEditCommandDomain, 4};
inline constexpr Guid TerrainDecreaseBrushStrengthCommand{TerrainEditCommandDomain, 5};
inline constexpr Guid TerrainIncreaseBrushStrengthCommand{TerrainEditCommandDomain, 6};
inline constexpr Guid TerrainDecreaseBrushFalloffCommand{TerrainEditCommandDomain, 7};
inline constexpr Guid TerrainIncreaseBrushFalloffCommand{TerrainEditCommandDomain, 8};
inline constexpr Guid TerrainDecreaseBrushRotationCommand{TerrainEditCommandDomain, 9};
inline constexpr Guid TerrainIncreaseBrushRotationCommand{TerrainEditCommandDomain, 10};

// set에 명령을 정의한다. 이미 있는 id는 그대로 둔다. 오류는 ui::CommandSet::Add의 것이다.
//
// 사용 예(모듈 Startup):
//   ui::CommandSet set(allocator);
//   if (auto defined = DefineTerrainEditCommands(set); !defined) { return defined; }
//   auto token = shell->Commands().RegisterSet(TerrainEditCommandSetName, set, context.Lease());
Result<void> DefineTerrainEditCommands(ui::CommandSet& set) noexcept;

} // namespace rocks
