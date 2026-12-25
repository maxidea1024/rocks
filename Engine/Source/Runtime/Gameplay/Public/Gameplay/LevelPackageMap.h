#pragma once

#include <Core/Text/StringView.h>
#include <Gameplay/GameplayTypes.h>

namespace rocks {

// 레벨 패키지를 여는 맵이다(Docs/Design/EngineRuntime 40장 ERD230 — UE UEngine::LoadMap이 URL의
// 레벨 패키지를 여는 것). 쿠킹한 콘텐츠와 에디터 에셋 소스에서 같다. 연 레벨이 World의 주 Level이
// 되므로 그 WorldSettings가 게임에 쓰인다.
//
// - path: 레벨의 논리 경로다(예: "/Game/Maps/Valley"). World 이름도 이것이다. 돌려준 MapDesc가
//   빌린다. OpenWorld는 부르는 동안만 읽고, GameInstanceConfig::defaultMap에 두면 client가 사는
//   동안 살아 있어야 한다.
// - options: UE URL 옵션("?key=value" 이어붙임)이다. path처럼 빌린다.
//
// 돌려준 값의 나머지 칸(kind, directorType)은 기본값이라 필요하면 바꾼다. World에는 LevelLoader와
// AssetManager가 있어야 한다. LevelAssets 모듈이 World catalog에 LevelLoader를 올리므로
// GameInstanceConfig::moduleSubsystems가 참이면 된다.
//
// 사용 예:
//   GameInstanceConfig game;
//   game.moduleSubsystems = true;
//   game.defaultMap = LevelPackageMap("/Game/Maps/Valley");
//   // 게임 도중 이동
//   (void)instance.OpenWorld(LevelPackageMap("/Game/Maps/Harbor", "?start=North"));
//
// 오류는 맵을 열 때 OpenWorld가 돌려준다: LevelLoader가 없는 World NotFound, AssetManager가 없음
// Unsupported, 경로의 에셋이 콘텐츠에 없음 NotFound(모두 Error 로그), 그 밖은
// LevelLoader::PrepareLevelNow와 AdoptPreparedLevel의 오류다.
//
// 스레드: 어디서든 만들 수 있다. 여는 함수는 게임 스레드에서 불린다.
ROCKS_GAMEPLAY_API MapDesc LevelPackageMap(StringView path, StringView options = {}) noexcept;

} // namespace rocks
