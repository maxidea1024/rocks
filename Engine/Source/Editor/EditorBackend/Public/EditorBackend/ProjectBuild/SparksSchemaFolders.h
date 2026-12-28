#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// schema 폴더를 찾을 프로젝트와 SDK다. projectDirectory, projectName, configuration의 규칙은
// SparksProgramFile과 같고, sdkRoot는 SdkBuildTool::SdkRoot()다.
struct SparksSchemaLocation {
    StringView projectDirectory;
    StringView projectName;
    StringView configuration;
    StringView sdkRoot;
};

// 프로젝트의 Sparks 원문을 컴파일할 때 읽는 schema 폴더를 찾는다. 저장 컴파일(Rocks.Build
// SparksCompileRunner)이 `--schema`로 넘기는 폴더와 같고 차례도 같다(Docs/Design/LevelScript
// 11.10절 LS4c5): SDK의 엔진 schema, 프로젝트 Editor 타깃 출력의 게임 schema, 있으면 프로젝트의
// 리터럴 사전.
//
// 값 false는 필요한 폴더가 없음이고 까닭이 problem에 있다(영어 한 문장). 오류: SparksProgramFile의
// 오류, 빈 sdkRoot InvalidArgument, 폴더 상태 조회 실패는 그 FileStatus의 오류, 할당 실패. true가
// 아니면 out은 비어 있다.
//
// 사용 예:
//   Array<String> schemas(allocator);
//   String problem(allocator);
//   auto found = FindSparksSchemaFolders(files, location, schemas, problem);
//   if (found && !found.Value()) { /* problem을 보인다 */ }
ROCKS_EDITORBACKEND_API Result<bool> FindSparksSchemaFolders(platform::FileSystem& files,
                                                             const SparksSchemaLocation& location,
                                                             Array<String>& out,
                                                             String& problem) noexcept;

} // namespace rocks::editor
