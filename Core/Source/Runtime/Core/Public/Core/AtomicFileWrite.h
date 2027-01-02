#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 작은 파일의 원자 교체 쓰기다(Docs/Design/AssetSystem 7.1절 16·17·10.2절 "A4d 구현 세부" — 색인
// 캐시·별칭 표·쿠킹 매니페스트·쿠킹 보고서, 셸 배치·최근 프로젝트, 사용자 설정·설정 화면 프로젝트
// 파일이 함께 쓴다). `<directory>/<fileName>.<36자 소문자 guid>.tmp`에 쓰고 Flush·Close한 뒤
// Replace한다. 고아 임시 파일 정리(AssetDatabase TemporaryFiles — Content·Intermediate·Config)가 이
// 모양의 이름을 지운다.
//
// 사용 예:
//   auto written = WriteFileAtomically(files, allocator, directory, "CookedManifest.rman", bytes);
//   if (written && written.Value().notDurable) { /* 경고 */ }
namespace rocks {

// 임시 파일 이름 끝이다(`.<guid>` 뒤).
inline constexpr StringView AtomicTempSuffix = ".tmp";

// 교체 결과다. notDurable이면 교체는 보이지만 디렉터리 동기화를 확인하지 못했다(Replace의
// NotDurable — 호출자가 경고로 보고하거나 무시한다).
struct AtomicWriteOutcome {
    bool notDurable = false;
};

// directory를 만들고(없으면) bytes로 fileName을 교체한다. 오류: 디렉터리 만들기·임시 파일 만들기·
// 쓰기·Flush·Close·교체 IO(FileErrorCode — 임시 파일은 지운다, 대상은 그대로), 임시 이름 발급
// 실패, 할당 실패.
ROCKS_CORE_API Result<AtomicWriteOutcome>
WriteFileAtomically(platform::FileSystem& files, Allocator& allocator, StringView directory,
                    StringView fileName, Span<const uint8> bytes) noexcept;

// 위와 같되 대상을 경로 하나로 받는다. 사용자가 준 경로를 나눴다가 다시 붙이지 않으므로 루트 바로
// 아래("/list.json"), 드라이브 상대("C:list.json"), 이름뿐인 경로도 그 경로를 그대로 연 것과 같은
// 파일이 된다. 오류: path가 비었거나 구분자로 끝나면 InvalidArgument, 그 밖은 위와 같다.
//
//   auto written = WriteFileAtomically(files, allocator, settings.levelsPath, bytes);
ROCKS_CORE_API Result<AtomicWriteOutcome> WriteFileAtomically(platform::FileSystem& files,
                                                              Allocator& allocator, StringView path,
                                                              Span<const uint8> bytes) noexcept;

} // namespace rocks
