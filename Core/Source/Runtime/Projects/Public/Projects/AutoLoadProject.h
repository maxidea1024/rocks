#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 자동 로드 프로젝트 파일이다(Docs/Design/RocksStrata 43장 STD262·STD263 — UE
// `<프로그램 폴더>/AutoLoadProject.txt`). 프로젝트 인자 없이 켠 에디터가 마지막 프로젝트로 바로
// 뜨는지를 이 파일 하나로 정한다. Launch가 부트할 때 읽고, 에디터가 설정을 바꿀 때 고친다.
//
// - 파일이 있으면 "Most Recent Project", 없으면 "Home Panel"이다. 내용은 기술자(`.rocksproject`)
//   경로 한 줄(UTF-8)이고 비어 있을 수 있다(아직 연 프로젝트가 없음).
// - `<파일>.InProgress`는 자동 로드를 시작했지만 첫 화면까지 가지 못했다는 표지다. 다음 부트는
//   표지가 있으면 자동 로드를 건너뛴다(깨진 프로젝트에서 빠져나오는 길이다).
//
// 사용 예:
//   String file(allocator);
//   if (MakeUserDataPath("RocksStrata/AutoLoadProject.txt", file)) {
//       String project(allocator);
//       auto exists = ReadAutoLoadProject(file.View(), project);
//       const bool mostRecent = exists && exists.Value();
//   }
//
// file은 UTF-8 경로('/' 구분자)다. 스레드: 어느 스레드에서든 부를 수 있다. 같은 파일을 여러 곳에서
// 함께 고치지 않는 것은 부르는 쪽 몫이다.
namespace rocks {

// 자동 로드 파일의 최대 크기다(경로 한 줄이다. 넘으면 우리 파일이 아니다).
inline constexpr uint64 MaxAutoLoadProjectFileBytes = 64 * 1024;

// 진행 표지 파일 이름 끝이다(자동 로드 파일 경로 뒤에 붙는다).
inline constexpr StringView AutoLoadInProgressSuffix = ".InProgress";

// `<UserData>/<relative>` 경로를 out에 쓴다(구분자는 '/'). 폴더를 만들지 않는다. 오류: 빈
// relative는 InvalidArgument, OS가 사용자 폴더를 주지 못하면 FileErrorCode, 할당 실패(OutOfMemory).
// 실패하면 out은 빈 문자열이다.
ROCKS_PROJECTS_API Result<void> MakeUserDataPath(StringView relative, String& out) noexcept;

// 파일을 읽어 기술자 경로를 project에 둔다(끝 줄바꿈은 뺀다). 반환값은 파일이 있었는지다. 없으면
// project는 비고 false다. 오류: 상한을 넘으면 CapacityExceeded, UTF-8이 아니거나 여러 줄이거나
// NUL이 있으면 CorruptData, 읽기 실패는 FileErrorCode, 할당 실패. 실패하면 project는 빈 문자열이다.
ROCKS_PROJECTS_API Result<bool> ReadAutoLoadProject(StringView file, String& project) noexcept;

// 파일을 project 한 줄로 바꾼다(없으면 폴더까지 만든다, 원자 교체). 빈 project는 빈 파일을 쓴다.
// 오류: 빈 file·읽을 수 없는 project(ReadAutoLoadProject 규칙)는 InvalidArgument, 쓰기 실패는
// FileErrorCode(앞 파일은 그대로다), 할당 실패.
ROCKS_PROJECTS_API Result<void> WriteAutoLoadProject(StringView file, StringView project) noexcept;

// 파일을 지운다. 없으면 성공이다. 오류: 지우기 실패는 FileErrorCode.
ROCKS_PROJECTS_API Result<void> RemoveAutoLoadProject(StringView file) noexcept;

// 진행 표지가 있는지, 쓰기(빈 파일), 지우기(없으면 성공)다. file은 자동 로드 파일 경로다(끝에
// AutoLoadInProgressSuffix를 붙이는 것은 함수 몫이다). 오류: 빈 file은 InvalidArgument, IO 실패는
// FileErrorCode, 할당 실패.
ROCKS_PROJECTS_API Result<bool> HasAutoLoadInProgress(StringView file) noexcept;
ROCKS_PROJECTS_API Result<void> WriteAutoLoadInProgress(StringView file) noexcept;
ROCKS_PROJECTS_API Result<void> RemoveAutoLoadInProgress(StringView file) noexcept;

} // namespace rocks
