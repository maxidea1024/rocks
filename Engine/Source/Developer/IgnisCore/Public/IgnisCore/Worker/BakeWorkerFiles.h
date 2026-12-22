#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Worker/BakeUnitFileMatch.h>

// 결과 폴더의 파일 이름이다(Docs/Design/Ignis 14.10.12절).
//
//   <결과 폴더>/units/<단위 번호 16진 8자리>.rigu
//   <결과 폴더>/result.rigr
//   <결과 폴더>/diagnostics.json
namespace rocks::ignis {

inline constexpr StringView BakeUnitFolderName = "units";
inline constexpr StringView BakeUnitFileExtension = ".rigu";
inline constexpr StringView BakeResultFileName = "result.rigr";
inline constexpr StringView BakeDiagnosticFileName = "diagnostics.json";

// 단위 파일의 이름이다(폴더 없이). 예: BakeUnitFileName(18, allocator) → "00000012.rigu"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> BakeUnitFileName(uint32 unit, Allocator& allocator) noexcept;

// name(폴더 없이)을 해석한다. 우리가 만든 이름이 아니면 isUnitFile이 false다. 그런 파일은 지우지
// 않는다.
ROCKS_IGNISCORE_API BakeUnitFileMatch MatchBakeUnitFileName(StringView name) noexcept;

// name(폴더 없이)이 result.rigr이나 diagnostics.json을 쓰다 만 임시 파일인지다.
ROCKS_IGNISCORE_API bool IsBakeOutputTemporary(StringView name) noexcept;

} // namespace rocks::ignis
