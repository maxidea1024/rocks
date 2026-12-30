#pragma once

#include <TextureTools/SparseVolumeTextureBuild.h>

// 빌더 안에서만 쓰는 원본 만들기 단계다(원본 bulk 풀기가 같은 규칙으로 원본을 채운다).
namespace rocks::svt_build {

// 입력을 검사하고 header·양자화 fallback·빈 mip 0 page table을 만든다. 오류는
// CreateSparseVolumeTextureSource의 입력 검사와 같다.
Result<void> BeginSource(const SparseVolumeTextureCreateInfo& info,
                         SparseVolumeTextureSource& out) noexcept;

// mip 0에 tile tileCount개를 잡고 양자화 fallback으로 채운다.
Result<void> AllocateSourceTiles(SparseVolumeTextureSource& source, uint32 tileCount) noexcept;

// 덧댄 18³ tile 안에서 tile의 안쪽 voxel (0, y, z)의 voxel 번호다.
int64 PaddedRowStart(uint32 tile, int32 y, int32 z) noexcept;

} // namespace rocks::svt_build
