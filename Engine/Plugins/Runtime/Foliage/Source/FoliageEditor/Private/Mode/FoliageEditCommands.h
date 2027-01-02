#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

namespace ui {

class CommandSet;

} // namespace ui

// 식생 모드의 명령이다(Docs/Design/Foliage 11.7절 — UE FFoliageEditCommands). 사용자가 고친
// 단축키가 이 id로 저장되므로 값을 바꾸지 않는다.
inline constexpr StringView FoliageEditCommandSetName = "FoliageEditor";
inline constexpr uint64 FoliageEditCommandDomain = 0x464f4c4941474531ull;
inline constexpr Guid FoliageDecreaseBrushSizeCommand{FoliageEditCommandDomain, 1};
inline constexpr Guid FoliageIncreaseBrushSizeCommand{FoliageEditCommandDomain, 2};
inline constexpr Guid FoliageDecreasePaintDensityCommand{FoliageEditCommandDomain, 3};
inline constexpr Guid FoliageIncreasePaintDensityCommand{FoliageEditCommandDomain, 4};
inline constexpr Guid FoliageDecreaseEraseDensityCommand{FoliageEditCommandDomain, 5};
inline constexpr Guid FoliageIncreaseEraseDensityCommand{FoliageEditCommandDomain, 6};
inline constexpr Guid FoliageReflectSelectionCommand{FoliageEditCommandDomain, 7};
// 고른 식생 볼륨을 다시 뿌리고 지운다. 식생 모드가 아니어도 된다(FoliageVolumeCommands).
inline constexpr Guid FoliageResimulateCommand{FoliageEditCommandDomain, 8};
inline constexpr Guid FoliageClearVolumesCommand{FoliageEditCommandDomain, 9};

// set에 명령을 정의한다. 이미 있는 id는 그대로 둔다. 오류는 ui::CommandSet::Add의 것이다.
//
// 사용 예(모듈 Startup):
//   if (auto defined = DefineFoliageEditCommands(set); !defined) { return defined; }
//   auto token = shell->Commands().RegisterSet(FoliageEditCommandSetName, set, context.Lease());
Result<void> DefineFoliageEditCommands(ui::CommandSet& set) noexcept;

} // namespace rocks
