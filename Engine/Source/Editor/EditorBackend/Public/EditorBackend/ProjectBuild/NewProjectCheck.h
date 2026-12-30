#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 프로젝트 이름의 글자 수다(`new-project`와 같다 — Docs/Design/ProjectFiles.ko.md 11.3절).
inline constexpr usize MinProjectNameLength = 3;
inline constexpr usize MaxProjectNameLength = 32;
// 프로젝트 파일 경로의 글자 수 상한이다. 그 아래 빌드 결과가 Windows 경로 한도(260)에 든다.
inline constexpr usize MaxProjectPathLength = 200;

// 새 프로젝트를 만들 수 없는 까닭이다(Docs/Design/RocksStrata 43.4.3절 4). 앞의 것이 먼저다.
enum class NewProjectProblem : uint8 {
    None,
    // 위치가 비었거나 절대 경로가 아니거나 쓸 수 없는 폴더 이름이 있다(Windows는 빈칸이나 점으로
    // 끝나는 이름도).
    BadLocation,
    NameMissing,
    NameHasSpace,
    // 첫 글자가 대문자 영문이 아니다.
    NameStart,
    // 영문, 숫자, '_' 밖의 글자가 있다.
    NameCharacters,
    NameLength,
    // 엔진이나 C++, Windows가 쓰는 이름이다.
    NameReserved,
    // 템플릿 이름을 담았다.
    NameHasTemplate,
    PathTooLong,
    UnderEngine,
    UnderSdk,
    // 폴더에 파일이 있거나 같은 이름의 파일이 있다.
    FolderNotEmpty,
};

// 만들 프로젝트다. 글은 호출하는 동안만 빌린다.
struct NewProjectPlace {
    // 프로젝트 폴더가 들어갈 폴더(절대 경로 — 없어도 된다)와 프로젝트 이름이다.
    StringView location{};
    StringView name{};
    // 고른 템플릿의 이름(ProjectTemplate::templateName)이다. 비면 보지 않는다.
    StringView templateName{};
    // 엔진 폴더(FindEngineDirectory)다. 비면 보지 않는다.
    StringView engineDirectory{};
    // 설치 SDK의 뿌리(FindSdkBuildTool)다. 비면 보지 않는다. SDK 안의 프로젝트는 만든 뒤 빌드할 수
    // 없다.
    StringView sdkRoot{};
};

// place에 프로젝트를 만들 수 있는지 본다. 첫 까닭 하나를 준다. 이름이 SDK의 모듈과 겹치는지는
// 만드는 명령이 본다. 오류: 할당 실패, 폴더를 읽지 못함.
//
// 사용 예:
//   auto problem = CheckNewProject(allocator, {.location = "D:/Games", .name = "MyProject"});
//   const bool canCreate = problem && problem.Value() == NewProjectProblem::None;
ROCKS_EDITORBACKEND_API Result<NewProjectProblem>
CheckNewProject(Allocator& allocator, const NewProjectPlace& place) noexcept;

// name에서 쓸 수 없는 글자를 처음 나온 순서로 한 번씩 out에 담는다(NameCharacters의 문구). 오류:
// 할당 실패.
ROCKS_EDITORBACKEND_API Result<void> CollectBadProjectNameCharacters(StringView name,
                                                                     String& out) noexcept;

// 새 창이 처음 보이는 이름이다: `MyProject`, 쓸 수 없으면 뒤에 2부터 999까지 붙인다. 모두 쓸 수
// 없으면 `MyProject`다. place.name은 보지 않는다. 오류: 할당 실패.
ROCKS_EDITORBACKEND_API Result<void>
MakeDefaultProjectName(Allocator& allocator, const NewProjectPlace& place, String& out) noexcept;

} // namespace rocks::editor
