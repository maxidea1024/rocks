#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 엔진 폴더 기준 파일 하나의 기본 읽기 상한(byte)이다.
inline constexpr uint64 DefaultMaxEngineFileBytes = 256ull * 1024 * 1024;

// 엔진 폴더(FindEngineDirectory) 기준 relative 파일 전체를 out에 읽는다(도구가 ICU 데이터·도구
// 글꼴· 그림·문자열 표를 읽는다 — Docs/Design/RocksStrata 16.4절). 오류: 엔진 폴더나 파일이 없으면
// NotFound, 경로가 상한을 넘으면 Overflow, 파일이 maxBytes보다 크면 CapacityExceeded, 그 밖의 읽기
// 오류는 그 오류다. 실패하면 out의 내용은 정하지 않는다. 로그는 남기지 않는다(호출자가 문맥과 함께
// 남긴다).
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto read = ReadEngineFile("Content/Ui/Strings.json", DefaultMaxEngineFileBytes, bytes);
//       !read) {
//       Log::Error(LogTool, "Strings could not be read ({Error})", ErrorCodeName(read.Error()));
//   }
ROCKS_HOSTCONFIG_API Result<void> ReadEngineFile(StringView relative, uint64 maxBytes,
                                                 Array<uint8>& out) noexcept;

} // namespace rocks
