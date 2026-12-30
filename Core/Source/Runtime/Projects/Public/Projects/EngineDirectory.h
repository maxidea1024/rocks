#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 엔진 폴더 찾기다(UE FPaths::EngineDir 대응). 설정 층·엔진 콘텐츠·엔진 플러그인 기술자가 이
// 폴더를 기준으로 한다. Launch가 프로젝트를 열 때 엔진 플러그인 폴더를 찾아야 하므로(Docs/Design/
// RocksStrata 30.4절 5) 부트 모듈인 Projects에 둔다.
namespace rocks {

// 실행 파일 위쪽 폴더에서 `Engine/Config` 폴더를 가진 첫 폴더를 찾아 그 `Engine` 경로를 out에 NUL로
// 끝내 쓴다(빌드 출력이 저장소·설치 폴더 안에 있다). SetEngineDirectoryOverride가 있으면 그
// 경로다(Docs/Design/AssetSystem 4.7절 1 — `--engine-dir`). 반환: 경로 byte 수. 오류: 찾지 못하면
// NotFound, 실행 파일 경로를 얻지 못하면 그 파일 상태의 오류, out이 작으면 CapacityExceeded.
//
// 사용 예:
//   char engine[4096];
//   if (auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine))); found) {
//       // engine == "D:/Rocks/Engine", found.Value() == 15
//   }
ROCKS_PROJECTS_API Result<usize> FindEngineDirectory(Span<char> out) noexcept;

// SetEngineDirectoryOverride가 받는 경로의 byte 상한이다.
inline constexpr usize MaxEngineDirectoryOverrideBytes = 4095;

// FindEngineDirectory의 프로세스 전역 재정의를 둔다(빈 directory는 지운다 — 다시 실행 파일 기준).
// 명령줄 `--engine-dir=<경로>`를 호스트가 시작 때 한 번 건다(Docs/Design/AssetSystem 4.7절 1 —
// 콘텐츠·셰이더·형식 정의·설정이 모두 같은 엔진을 보게). 경로는 그대로 복사하고 검사하지 않는다.
// 스레드: FindEngineDirectory를 부르는 다른 스레드가 없을 때(시작) 부른다. 오류: 경로가
// MaxEngineDirectoryOverrideBytes를 넘으면 CapacityExceeded(재정의는 그대로).
//
// 사용 예:
//   if (auto set = SetEngineDirectoryOverride("D:/Rocks/Engine"); !set) { return set; }
ROCKS_PROJECTS_API Result<void> SetEngineDirectoryOverride(StringView directory) noexcept;

} // namespace rocks
