#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>

// sparse volume texture 한 프레임의 에디터 원본이다(Docs/Design/Renderer 48.11절 4). 임포터가
// 채우고 쿠킹 처리기가 읽는다. 형식·fallback은 모든 프레임이 같으므로 에셋(SparseVolumeTexture)의
// formatA·formatB·fallbackA·fallbackB를 쓴다. 좌표는 볼륨 기준이다: 모든 프레임의 active 범위를
// 합친 상자의 최소가 (0, 0, 0)이다.
namespace rocks {

ROCKS_STRUCT()
struct SparseVolumeTextureSourceFrame {
    ROCKS_GENERATED_BODY()

    // 이 프레임의 voxel 범위 [aabbMin, aabbMax)다. 데이터가 없는 프레임은 [0, 1)³이다.
    ROCKS_PROPERTY() IntVec3 aabbMin;
    ROCKS_PROPERTY() IntVec3 aabbMax;
    // 프레임 voxel 공간 → 볼륨 로컬 공간이다.
    ROCKS_PROPERTY() Transform3d transform;
    // 데이터가 있는 tile의 voxel이다. 배치는 TextureTools의
    // EncodeSparseVolumeTextureSource·DecodeSparseVolumeTextureSource가 정한다.
    ROCKS_PROPERTY() BulkDataRef bulk;
};

// 프레임들이 정하는 에셋 값이다.
struct SparseVolumeTextureSourceSize {
    // 모든 프레임 aabbMax의 최대다(UE VolumeResolution). 프레임이 없으면 0이다.
    IntVec3 volumeResolution;
    // 모든 프레임을 합친 상자의 mip 수다. 프레임이 없으면 0이다.
    int32 mipCount = 0;
};

// 프레임들의 볼륨 해상도와 mip 수를 구한다. 임포터가 에셋 칸을 채우고 쿠킹이 다시 계산할 때 쓴다.
//
// 사용 예:
//   const SparseVolumeTextureSourceSize size =
//       DescribeSparseVolumeTextureSource(texture.sourceFrames.View());
//   texture.volumeResolution = size.volumeResolution;
//   texture.mipCount = size.mipCount;
ROCKS_TEXTURE_API SparseVolumeTextureSourceSize
DescribeSparseVolumeTextureSource(Span<const SparseVolumeTextureSourceFrame> frames) noexcept;

} // namespace rocks
