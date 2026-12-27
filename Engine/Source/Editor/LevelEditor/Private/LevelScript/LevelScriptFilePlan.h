#pragma once

#include "LevelScriptSource.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::sparks::tools {

class LevelScriptWorkspace;

} // namespace rocks::sparks::tools

namespace rocks::editor {

// 레벨 스크립트 파일을 패키지 안에서 두는 폴더다(Docs/Design/LevelScript 4.8절 "생성 경로").
inline constexpr StringView LevelScriptFolder = "Levels";

// 레벨이 있는 자리다. 모두 파일 시스템의 폴더 경로다.
struct LevelScriptPlace {
    // 레벨 파일이 든 폴더다.
    StringView levelFolder;
    // 레벨의 콘텐츠를 가진 플러그인이나 프로젝트의 폴더다.
    StringView ownerFolder;
    // ownerFolder가 프로젝트면 플러그인 폴더들이다. 플러그인의 패키지는 프로젝트 레벨의 후보가
    // 아니다.
    Span<const StringView> pluginFolders;
};

// 레벨 스크립트를 둘 수 있는 패키지의 번호(LevelScriptWorkspace::Package)를 읽은 순서로 out에
// 둔다(11.10절 LS4c4 "패키지 고르기"). 레벨 폴더 자신이나 그 조상이 패키지면 가장 가까운 그것
// 하나다. 비어 있으면 레벨의 소유자에게 패키지가 없다. 오류: 할당 실패(out은 비어 있다), 경로가
// 바르지 않으면 Path::IsUnder의 오류.
Result<void> FindLevelScriptPackages(const sparks::tools::LevelScriptWorkspace& scripts,
                                     const LevelScriptPlace& place, Array<usize>& out) noexcept;

// 기반 클래스의 도구 이름(TypeSchema::toolName)을 원문에 쓸 모양으로 바꾼다. 작업 공간에 있는
// Sparks 클래스가 아니면 C++ 클래스로 본다. 결과의 글자는 scripts와 toolName의 것이다.
LevelScriptBase ResolveLevelScriptBase(const sparks::tools::LevelScriptWorkspace& scripts,
                                       StringView toolName) noexcept;

// 레벨이 쓸 스크립트 파일이다.
struct LevelScriptFilePlan {
    explicit LevelScriptFilePlan(Allocator& allocator) noexcept
        : file(allocator), toolName(allocator), source(allocator) {
    }

    // 파일의 전체 경로다.
    String file;
    // 컴파일한 클래스의 도구 이름이다(`Levels.Stage01.Stage01`). 이 이름으로 등록될 클래스를
    // 기다린다.
    String toolName;
    // 새 파일의 내용이다. 이미 있는 파일을 쓰면 비어 있다.
    String source;
    bool exists = false;
};

// package의 path(`Levels/Stage01`)에 레벨 스크립트를 둘 계획을 세운다. 그 경로에 LevelScript 파생
// 클래스가 있으면 그 파일을 쓴다(LD19). 이름이 이미 쓰이면 번호를 붙인다. 번호를 붙인 이름에 있는
// 다른 레벨의 스크립트는 쓰지 않고 다음 번호로 간다. 파일을 쓰지 않는다.
//
// 값 false는 만들 수 없음이고 까닭이 problem에 있다(쓸 수 없는 기반, 컴파일되지 않는 내용, 막힌
// 폴더). 오류: 할당 실패, 번호가 모두 쓰임 CapacityExceeded. true가 아니면 out은 그대로다.
//
// 사용 예:
//   LevelScriptFilePlan plan(allocator);
//   Text problem;
//   auto planned = PlanLevelScriptFile(scripts, package, "Levels/Stage01", base, plan, problem);
//   if (planned && planned.Value() && !plan.exists) {
//       auto written = WriteLevelScriptFile(files, plan);
//   }
Result<bool> PlanLevelScriptFile(const sparks::tools::LevelScriptWorkspace& scripts, usize package,
                                 StringView path, const LevelScriptBase& base,
                                 LevelScriptFilePlan& out, Text& problem) noexcept;

// plan의 새 파일을 만든다. 없는 폴더도 만든다. 이미 파일이 있으면 덮어쓰지 않는다. 오류: 파일이
// 있음 AlreadyExists, 그 밖은 파일 오류(FileErrorCode). 쓰다가 실패하면 만든 파일을 지운다.
Result<void> WriteLevelScriptFile(platform::FileSystem& files,
                                  const LevelScriptFilePlan& plan) noexcept;

// 패키지가 없는 프로젝트에 만드는 패키지 폴더의 이름이다.
inline constexpr StringView ProjectScriptsFolder = "Scripts";

// projectFolder에 `Scripts/SparksPackage.json5`를 만들고 그 폴더의 경로를 folder에 둔다. 패키지
// 이름은 프로젝트 이름을 Sparks 이름 규칙으로 바꾼 것이고 profile은 core다. 오류는
// WriteLevelScriptFile과 같다.
Result<void> CreateProjectScriptsPackage(platform::FileSystem& files, StringView projectFolder,
                                         StringView projectName, String& folder) noexcept;

} // namespace rocks::editor
