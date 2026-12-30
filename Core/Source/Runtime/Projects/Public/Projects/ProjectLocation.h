#pragma once

#include <Core/Text/String.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 프로젝트 폴더 찾기다(Docs/Design/RocksStrata 30장 — UE FPaths::GetProjectFilePath·
// FProjectDescriptor 위치 규칙 대응). 프로젝트 폴더는 기술자 `<이름>.rocksproject` 파일을 가진
// 폴더이고, 프로젝트 이름은 기술자 파일 이름(확장자 제외)이다. 결과 경로의 구분자는 '/'다.
namespace rocks {

// 프로젝트 기술자 파일 확장자다.
inline constexpr StringView ProjectDescriptorExtension = ".rocksproject";

// start 폴더부터 위로 올라가며 프로젝트 기술자를 가진 첫 폴더를 찾는다. directory에 그 폴더,
// name에 기술자 이름을 쓴다. 기술자가 여럿이면 이름 byte 순서로 첫 것이다.
//
// 사용 예(작업 폴더 기준 도구):
//   String directory(allocator), name(allocator);
//   if (auto found = FindProjectFrom(workingDirectory, directory, name); !found) { ... }
//
// 오류: 없으면 NotFound, 파일 시스템 오류(FileErrorCode), 할당 실패.
ROCKS_PROJECTS_API Result<void> FindProjectFrom(StringView start, String& directory,
                                                String& name) noexcept;

// 호스트의 프로젝트 인자를 푼다(위로 올라가지 않는다 — 사람이 준 경로 그대로). argument가
// `<이름>.rocksproject` 파일이면 그 폴더와 이름, 폴더면 그 폴더와 그 안 기술자 이름(여럿이면 이름
// byte 순서로 첫 것)이다. directory는 끝 '/'가 없다(루트·드라이브 루트는 그대로). 구분자 없는 상대
// 기술자 파일("Scene.rocksproject")의 폴더는 "."이다.
//
// 사용 예(Launch의 프로젝트 인자 — Docs/Design/RocksStrata 30.4절 6):
//   String directory(allocator), name(allocator);
//   if (auto resolved = ResolveProjectArgument("D:/Games/Scene", directory, name); !resolved) { ...
//   }
//
// 오류: 빈 인자 InvalidArgument, 기술자 파일·폴더가 없거나 폴더에 기술자가 없으면 NotFound, 파일
// 시스템 오류(FileErrorCode), 할당 실패.
ROCKS_PROJECTS_API Result<void> ResolveProjectArgument(StringView argument, String& directory,
                                                       String& name) noexcept;

// 실행 파일 폴더부터 FindProjectFrom을 한다(게임·에디터 실행 파일이 프로젝트 출력 폴더 안에 있을
// 때). 오류: 실행 파일 경로를 얻지 못하면 그 오류, 그 밖은 FindProjectFrom과 같다.
ROCKS_PROJECTS_API Result<void> FindProjectDirectory(String& directory, String& name) noexcept;

} // namespace rocks
