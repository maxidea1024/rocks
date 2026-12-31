#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Worker/BakeNumberedFileMatch.h>

// 결과 폴더의 파일 이름이다(Docs/Design/Ignis 14.10.12절).
//
//   <결과 폴더>/units/<단위 번호 16진 8자리>.rigu
//   <결과 폴더>/final/<할당 번호 16진 8자리>.rigl
//   <결과 폴더>/final/<할당 번호 16진 8자리>.texels
//   <결과 폴더>/final/volume.rigv
//   <결과 폴더>/preview/<번호 16진 8자리>.tiles, .volume (굽는 동안만 — 14.20.5절)
//   <결과 폴더>/result.rigr
//   <결과 폴더>/diagnostics.json
namespace rocks::ignis {

inline constexpr StringView BakeUnitFolderName = "units";
inline constexpr StringView BakeUnitFileExtension = ".rigu";
inline constexpr StringView BakeAllocationFolderName = "final";
inline constexpr StringView BakeAllocationFileExtension = ".rigl";
// 할당의 texel 상태다(LightmapTexelMarkFile.h). 결과의 checksum에 들지 않고, 없어도 결과는
// 온전하다.
inline constexpr StringView BakeTexelMarkFileExtension = ".texels";
// 볼륨 라이트맵의 파일이고 BakeAllocationFolderName 안에 있다. 볼륨이 없으면 파일도 없다.
inline constexpr StringView BakeVolumeFileName = "volume.rigv";
// 미리보기의 tile 묶음과 볼륨이다. 번호는 둘이 함께 센다.
inline constexpr StringView BakePreviewFolderName = "preview";
inline constexpr StringView BakePreviewTilesFileExtension = ".tiles";
inline constexpr StringView BakePreviewVolumeFileExtension = ".volume";
inline constexpr StringView BakeResultFileName = "result.rigr";
inline constexpr StringView BakeDiagnosticFileName = "diagnostics.json";

// 단위 파일의 이름이다(폴더 없이). 예: BakeUnitFileName(18, allocator) → "00000012.rigu"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> BakeUnitFileName(uint32 unit, Allocator& allocator) noexcept;

// 할당 파일의 이름이다(폴더 없이). 예: BakeAllocationFileName(18, allocator) → "00000012.rigl"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> BakeAllocationFileName(uint32 allocation,
                                                          Allocator& allocator) noexcept;

// 할당의 texel 상태 파일 이름이다(폴더 없이). 예: BakeTexelMarkFileName(18, allocator) →
// "00000012.texels"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> BakeTexelMarkFileName(uint32 allocation,
                                                         Allocator& allocator) noexcept;

// 미리보기 파일의 이름이다(폴더 없이). 예: BakePreviewTilesFileName(18, allocator) →
// "00000012.tiles"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> BakePreviewTilesFileName(uint32 number,
                                                            Allocator& allocator) noexcept;
ROCKS_IGNISCORE_API Result<String> BakePreviewVolumeFileName(uint32 number,
                                                             Allocator& allocator) noexcept;

// name(폴더 없이)을 단위 파일 이름으로 해석한다. 우리가 만든 이름이 아니면 isMatch가 false다. 그런
// 파일은 지우지 않는다.
ROCKS_IGNISCORE_API BakeNumberedFileMatch MatchBakeUnitFileName(StringView name) noexcept;

// 위와 같고 할당 파일 이름을 해석한다.
ROCKS_IGNISCORE_API BakeNumberedFileMatch MatchBakeAllocationFileName(StringView name) noexcept;

// 위와 같고 texel 상태 파일 이름을 해석한다.
ROCKS_IGNISCORE_API BakeNumberedFileMatch MatchBakeTexelMarkFileName(StringView name) noexcept;

// 위와 같고 미리보기 파일 이름을 해석한다.
ROCKS_IGNISCORE_API BakeNumberedFileMatch MatchBakePreviewTilesFileName(StringView name) noexcept;
ROCKS_IGNISCORE_API BakeNumberedFileMatch MatchBakePreviewVolumeFileName(StringView name) noexcept;

// name(폴더 없이)이 volume.rigv나 result.rigr, diagnostics.json을 쓰다 만 임시 파일인지다.
ROCKS_IGNISCORE_API bool IsBakeOutputTemporary(StringView name) noexcept;

} // namespace rocks::ignis
