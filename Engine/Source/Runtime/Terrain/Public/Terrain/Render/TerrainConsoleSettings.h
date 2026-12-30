#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Result.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Render/TerrainViewMode.h>
#endif

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

#if ROCKS_WITH_EDITOR_DATA
namespace rocks::cvar {

template <class T>
class Watcher;

} // namespace rocks::cvar
#endif

namespace rocks::terrain {

// 지형 콘솔 변수와 품질 묶음을 context에 등록한다(Docs/Design/Terrain 3.8절). 제품에서는 Terrain
// 모듈의 수명 객체가 RegisterSettings에서 부르므로 따로 부르지 않는다. 모듈 객체 없이 지형을 그리는
// 시험·도구만 직접 부른다(렌더 연결이 있는 지형은 이 콘솔 변수를 읽고, 등록되지 않았으면
// Fatal이다).
//
// 인자: context는 아직 CompleteStartup하지 않은 설정 문맥이다. 영역 terrain은 렌더러 설정이 먼저
// 더했으면 그대로 쓴다. 오류: 콘솔 변수·품질 묶음 등록 오류를 그대로 돌려준다. 예:
//   if (terrain::RegisterTerrainConsoleSettings(context) && context.Sync() &&
//       context.CompleteStartup()) { /* World를 이 문맥으로 만든다 */ }
ROCKS_TERRAIN_API Result<void>
RegisterTerrainConsoleSettings(config::ConfigContext& context) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 콘솔 변수 terrain.debug_view_mode의 값이다(7.8.2절 — UE Landscape.DebugViewMode, 치트). 편집
// World의 표시(TerrainWorldDisplay)만 따른다. 등록하지 않았으면 Fatal이다. 예:
//   display.SetViewMode(terrain::ConsoleViewMode());
ROCKS_TERRAIN_API TerrainViewMode ConsoleViewMode() noexcept;

// 콘솔 변수 terrain.debug_view_mode를 바꾼다. 콘솔에 친 값과 같은 자리에 쓰므로 나중에 쓴 쪽이
// 이긴다. 다음 설정 Sync에 바뀐다. 오류: CVar::Set의 것(치트가 막혔으면 InvalidArgument). 예:
//   if (auto set = terrain::SetConsoleViewMode(TerrainViewMode::Lod); !set) { ... }
ROCKS_TERRAIN_API Result<void> SetConsoleViewMode(TerrainViewMode mode) noexcept;

// 콘솔 변수 terrain.debug_view_mode가 바뀌었는지 묻는 감시자를 만든다. SetConsoleViewMode로 쓴 값이
// 적용됐는지 볼 때 쓴다. 쓰는 쪽은 <Config/CVarAccess.h>를 include한다. 예:
//   auto watcher = terrain::WatchConsoleViewMode();
//   (void)watcher.Changed();   // 지금부터 본다
ROCKS_TERRAIN_API cvar::Watcher<TerrainViewMode> WatchConsoleViewMode() noexcept;

// 콘솔 변수 terrain.spline_falloff_modulation의 값이다(8.12.3절 — UE
// landscape.SplineFalloffModulation). 거짓이면 spline이 layer info의 변조 텍스처를 쓰지 않는다.
// 등록하지 않았으면 기본값(참)이다. 예:
//   if (!terrain::ConsoleSplineFalloffModulation()) { ... 변조 없이 칠한다 ... }
ROCKS_TERRAIN_API bool ConsoleSplineFalloffModulation() noexcept;

// 콘솔 변수 terrain.grass.map.max_rendering의 값이다(6.8.2절 — UE grass.GrassMap.
// MaxComponentsRendering). 에디터가 한 번에 그리는 grass map의 수다. 등록하지 않았으면
// 기본값(3)이다.
ROCKS_TERRAIN_API int32 ConsoleGrassMapMaxRendering() noexcept;

// 콘솔 명령 terrain.grass.map.rebuild를 부른 횟수다. 마지막으로 본 값과 다르면 모든 grass map을
// 다시 만든다. 게임 스레드에서 읽는다.
ROCKS_TERRAIN_API uint32 ConsoleGrassMapRebuildSerial() noexcept;

// 콘솔 명령 terrain.fix_patch_bindings와 terrain.forget_missing_patches를 부른 횟수다(15.7절,
// 15.8절). 쓰는 법은 위와 같다.
ROCKS_TERRAIN_API uint32 ConsoleFixPatchBindingsSerial() noexcept;
ROCKS_TERRAIN_API uint32 ConsoleForgetMissingPatchesSerial() noexcept;

// 콘솔 명령 terrain.update_brushes를 부른 횟수다(18.7절). 쓰는 법은 위와 같다.
ROCKS_TERRAIN_API uint32 ConsoleUpdateBrushesSerial() noexcept;
#endif

} // namespace rocks::terrain
