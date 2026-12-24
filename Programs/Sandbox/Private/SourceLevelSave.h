#pragma once

#include "SandboxShowcase.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace sandbox {

// 소스 쇼케이스의 장면을 레벨 패키지로 저장한다(`--save-level=<경로>` — Docs/Design/Terrain
// 9.7.7절). 엔진과 창 없이 에디터 World에 장면을 채우고 SaveLevel로 저장한다. 저장한 레벨을
// 쿠킹하면 에디터 데이터가 없는 게임 target이 `--level=<경로>`로 같은 장면을 연다. SandboxSource
// 모듈에만 있다.
//
// - showcase: 소스 쇼케이스(IsSourceShowcase)다.
// - projectDirectory: 저장할 프로젝트(`*.rocksproject`가 있는 디렉터리)다. 저장하는 동안 그 에셋
//   DB 잠금을 쥔다.
// - levelPath: 레벨의 논리 경로다(예: "/Game/Maps/Mountain"). 그 경로에 레벨이 이미 있으면 같은
//   에셋에 다시 저장해 AssetId를 지킨다.
//
// 저장했으면 참이다. 실패하면 거짓이고 까닭은 Error로 남긴다: 소스 쇼케이스가 아님, 다른 쪽이 쥔
// DB 잠금(Busy), 논리 경로가 아님, 그 경로의 에셋이 레벨이 아님, 장면 채우기와 저장의 오류.
//
// 사용 예:
//   const bool saved = SaveSourceShowcaseLevel(allocator, modules,
//   SandboxShowcase::TerrainMountain,
//                                              "Programs/Sandbox/TestContent",
//                                              "/Game/Maps/Mountain");
//
// 스레드: 부른 스레드에서 모두 한다.
bool SaveSourceShowcaseLevel(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                             SandboxShowcase showcase, rocks::StringView projectDirectory,
                             rocks::StringView levelPath) noexcept;

} // namespace sandbox
