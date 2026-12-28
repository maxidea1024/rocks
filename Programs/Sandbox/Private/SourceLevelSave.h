#pragma once

#include "SandboxShowcase.h"
#include "SourceLevelSaveRequest.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Launch/Application.h>

namespace rocks {

class ModuleLoader;

namespace config {

class ConfigContext;

} // namespace config

} // namespace rocks

namespace sandbox {

struct EngineHostOptions;

// 소스 쇼케이스의 장면을 레벨 패키지로 저장한다(`--save-level=<경로>` — Docs/Design/Terrain
// 9.7.7절). 엔진과 창 없이 에디터 World에 장면을 채우고 SaveLevel로 저장한다. 저장한 레벨을
// 쿠킹하면 에디터 데이터가 없는 게임 target이 `--level=<경로>`로 같은 장면을 연다. SandboxSource
// 모듈에만 있다.
//
// - settings: 장면을 채우는 World가 읽을 설정이다. 게임 실행과 같은 문맥을 주어야 물리 설정과
//   프로젝트 WorldSettings 클래스가 게임과 같다.
// - showcase: 소스 쇼케이스(IsSourceShowcase)다.
// - projectDirectory: 저장할 프로젝트(`*.rocksproject`가 있는 디렉터리)다. 저장하는 동안 그 에셋
//   DB 잠금을 쥔다.
// - request: 레벨의 경로와, 저장하기 전에 지형에 적을 값이다.
//
// 저장했으면 참이다. 실패하면 거짓이고 까닭은 Error로 남긴다: 소스 쇼케이스가 아님, 다른 쪽이 쥔
// DB 잠금(Busy), 논리 경로가 아님, 그 경로의 에셋이 레벨이 아님, 쓸 수 없는 WorldSettings 클래스
// 설정, 장면 채우기, 지형 머티리얼 찾기, Polyte 묶음 만들기, 저장의 오류.
//
// 사용 예:
//   const bool saved = SaveSourceShowcaseLevel(allocator, modules, settings.Context(),
//                                              SandboxShowcase::TerrainMountain,
//                                              "Programs/Sandbox/TestContent",
//                                              {"/Game/Maps/Mountain"});
//
// 스레드: 부른 스레드에서 모두 한다.
bool SaveSourceShowcaseLevel(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                             rocks::config::ConfigContext& settings, SandboxShowcase showcase,
                             rocks::StringView projectDirectory,
                             const SourceLevelSaveRequest& request) noexcept;

// `--save-level` 실행 본문이다. 엔진 실행과 같은 설정(엔진 층 파일, options.configPath,
// options.arguments의 `--set`)을 읽고 options.showcase의 장면을 options.editorSourceProject의
// request.level에 저장한다. 둘 다 있어야 한다(Main이 확인한다).
//
// 성공 0, 저장 실패 1, 설정 오류 2다.
int RunSourceLevelSave(rocks::launch::ApplicationContext& context, const EngineHostOptions& options,
                       const SourceLevelSaveRequest& request) noexcept;

} // namespace sandbox
