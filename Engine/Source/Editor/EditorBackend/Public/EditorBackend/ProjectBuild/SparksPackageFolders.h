#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 프로젝트 아래 Sparks 패키지 폴더(`SparksPackage.json5`가 있는 폴더)를 찾는다. 빌드 도구
// (Rocks.Build SparksCompileRunner.PackageRoots)와 같은 규칙이라 그 도구가 컴파일할 패키지와 같다
// (Docs/Design/LevelScript 11.10절 LS4c4): IsSparksExcludedPath의 폴더와 skipFolder(설치 SDK —
// 비어도 된다) 아래로는 내려가지 않고, 패키지 안으로도 내려가지 않는다. out은 projectDirectory에
// 상대 경로를 '/'로 이은 폴더의 byte 순이다.
//
// 값 false는 빌드 도구가 거부할 프로젝트이고 까닭이 problem에 있다(영어 한 문장): 프로젝트 폴더
// 자체가 패키지, 폴더나 기술자 파일이 링크. 오류: 빈 projectDirectory InvalidArgument, 폴더 열거
// 실패는 그 FileStatus의 오류, 할당 실패. true가 아니면 out은 비어 있다.
//
// 사용 예:
//   Array<String> packages(allocator);
//   String problem(allocator);
//   auto found = FindSparksPackageFolders(files, project, sdk, packages, problem);
ROCKS_EDITORBACKEND_API Result<bool>
FindSparksPackageFolders(platform::FileSystem& files, StringView projectDirectory,
                         StringView skipFolder, Array<String>& out, String& problem) noexcept;

} // namespace rocks::editor
