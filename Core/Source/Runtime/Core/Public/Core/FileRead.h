#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 작은 파일 전체 읽기다(Docs/Design/AssetSystem 10.2절 "A4d 구현 세부" — 쿠킹 설정·쿠킹
// 매니페스트 등 상한이 있는 파일을 한 번에 읽는 곳이 함께 쓴다). 설정 폴더 원천의 파일 목록
// (ListDirectoryFiles — 태그 사전·입력 액션 이름 사전)과 하위 폴더 목록(ListDirectoryFolders —
// 번역 언어 폴더)도 여기 둔다.
namespace rocks {

// path 파일 전체를 out에 읽는다(out을 그 크기로 바꾼다). 파일이 없으면 existed = false로 성공한다
// (out은 비운다). 크기가 maxBytes를 넘으면 CapacityExceeded다(existed = true). 오류: 열기·크기·읽기
// IO 오류(FileErrorCode — 읽는 중 줄어들면 EndOfFile 대응), 할당 실패.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   bool existed = false;
//   if (auto read = ReadWholeFile(files, path, MaxBytes, bytes, existed); !read) { ... }
//   if (!existed) { /* 기본값 */ }
ROCKS_CORE_API Result<void> ReadWholeFile(platform::FileSystem& files, StringView path,
                                          uint64 maxBytes, Array<uint8>& out,
                                          bool& existed) noexcept;

// directory 폴더 바로 아래(하위 폴더 제외)에서 이름이 extension으로 끝나는(대소문자 구분) 일반
// 파일의 경로를 이름 byte 순으로 paths에 담는다(paths를 먼저 비운다). 경로는 directory와 이름을
// '/'로 잇는다(directory가 '/'·'\\'로 끝나면 그대로 붙인다). 폴더가 없으면 exists = false로
// 성공한다. 설정 폴더 원천(Docs/Design/TagDictionary.ko.md 7절, Docs/Design/InputActions 8.2절)이
// 함께 쓴다. 오류: 폴더 확인·열거 IO 오류(FileErrorCode), 할당 실패(OutOfMemory). 실패하면 paths는
// 비어 있다.
//
// 사용 예:
//   Array<String> paths(allocator);
//   bool exists = false;
//   if (auto listed = ListDirectoryFiles(files, "Config/Tags", ".json5", paths, exists); !listed) {
//       ...
//   }
ROCKS_CORE_API Result<void> ListDirectoryFiles(platform::FileSystem& files, StringView directory,
                                               StringView extension, Array<String>& paths,
                                               bool& exists) noexcept;

// directory 폴더 바로 아래 하위 폴더의 이름(경로 아님)을 이름 byte 순으로 names에 담는다(names를
// 먼저 비운다). 일반 파일·장치는 빼고, 항목 자체가 폴더인 것만 넣는다(Windows 폴더 link·junction은
// 폴더로, POSIX symlink는 넣지 않는다 — FileSystem::EnumerateDirectory의 항목 종류). 폴더가 없으면
// exists = false로 성공한다. 번역 언어 폴더 찾기(Docs/Design/Localization 8.3절)가 쓴다. 오류:
// 폴더 확인·열거 IO 오류(FileErrorCode), 할당 실패(OutOfMemory). 실패하면 names는 비어 있다.
//
// 사용 예:
//   Array<String> names(allocator);
//   bool exists = false;
//   if (auto listed = ListDirectoryFolders(files, "Content/Localization", names, exists); !listed)
//   {
//       ...
//   }
ROCKS_CORE_API Result<void> ListDirectoryFolders(platform::FileSystem& files, StringView directory,
                                                 Array<String>& names, bool& exists) noexcept;

} // namespace rocks
