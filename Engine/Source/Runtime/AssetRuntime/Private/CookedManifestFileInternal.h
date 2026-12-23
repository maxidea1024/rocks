#pragma once

#include <AssetRuntime/CookedManifestFile.h>
#include <Core/Containers/Array.h>

// 매니페스트 열기의 안쪽 함수다. 시험이 고장 난 FileSystem과 출시 빌드 정책을 넣어 본다.
namespace rocks::asset_runtime_detail {

// files에서 path 파일 전체를 out으로 읽는다. 오류: 없으면(일반 파일이 아니어도) NotFound, 크기가
// maxBytes를 넘으면 CapacityExceeded, 파일 오류는 FileErrorCode 대응, 할당 실패.
ROCKS_ASSETRUNTIME_API Result<void> ReadManifestFile(platform::FileSystem& files, StringView path,
                                                     uint64 maxBytes, Array<uint8>& out) noexcept;

// OpenCookedManifest의 몸통이다. requiresSignature는 출시 빌드 정책(봉투 없으면 실패)이다 — 제품
// 코드는 OpenCookedManifest만 부르고, 그 함수는 IsReleaseBuild를 준다.
ROCKS_ASSETRUNTIME_API Result<CookedManifest>
OpenCookedManifestAs(Allocator& allocator, platform::FileSystem& files, StringView cookedRoot,
                     const ContentTrust* trust, bool requiresSignature, StringBuilderBase& stage,
                     CookedManifestOpenInfo& info) noexcept;

} // namespace rocks::asset_runtime_detail
