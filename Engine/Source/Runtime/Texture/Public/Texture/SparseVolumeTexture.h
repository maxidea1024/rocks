#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <Texture/SparseVolumeTextureData.h>
#include <Texture/SparseVolumeTextureSourceFrame.h>
#include <Texture/TextureEnums.h>

// sparse volume texture 에셋이다(Docs/Design/Renderer 48.7절 3, UE 5.8 USparseVolumeTexture·
// UStreamableSparseVolumeTexture·UStaticSparseVolumeTexture·UAnimatedSparseVolumeTexture). 프레임은
// 에셋 안의 SparseVolumeTextureFrameData 배열이다(UE의 프레임 객체 USparseVolumeTextureFrame은 두지
// 않는다 — 소비자가 (에셋, 프레임 index)를 렌더러에 준다). 기본값은 UE 생성자 값이다. 쿠킹 데이터는
// 빌더 (TextureTools/SparseVolumeTextureBuild.h)가 채운다.
//
// 사용 예:
//   const SparseVolumeTexture& svt = ...;
//   for (int32 frame = 0; frame < svt.FrameCount(); ++frame) {
//       const SparseVolumeTextureFrameData& data = svt.frames[usize(frame)];
//   }
namespace rocks {

// SVT 공통 설정과 프레임이다(UE USparseVolumeTexture + UStreamableSparseVolumeTexture — 추상).
ROCKS_CLASS(Abstract)
class ROCKS_TEXTURE_API SparseVolumeTexture : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SparseVolumeTexture(Allocator& allocator) noexcept
        :
#if ROCKS_WITH_EDITOR_DATA
          sourceFrames(allocator),
#endif
          frames(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 가져온 원본이다(48.11절 4 — 번호 순). 쿠킹이 이것으로 frames를 만든다.
    ROCKS_PROPERTY(EditorOnly) Array<SparseVolumeTextureSourceFrame> sourceFrames;
#endif

    // 쿠킹한 프레임 수다(에디터 패키지에서는 0이다 — 원본 수는 sourceFrames.Size()).
    int32 FrameCount() const noexcept {
        return int32(frames.Size());
    }

    // 모든 프레임 AABB 합집합의 voxel 해상도다(UE VolumeResolution).
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture") IntVec3 volumeResolution;
    // 모든 프레임이 같이 쓰는 mip 수다(UE NumMipLevels).
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture") int32 mipCount = 0;
    // 속성 A·B의 PixelFormat 번호(0 = 없음)와 fallback 값이다(UE FormatA·FormatB·FallbackValueA·B).
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture") uint8 formatA = 0;
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture") uint8 formatB = 0;
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture", Advanced) Vec4 fallbackA {};
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Texture", Advanced) Vec4 fallbackB {};
    // 축마다 주소 방식이다(Wrap·Clamp·Mirror — Border는 빌드가 거부한다, UE AddressX·Y·Z).
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "X-axis Tiling Method")
    TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "Y-axis Tiling Method")
    TextureAddress addressY = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "Z-axis Tiling Method")
    TextureAddress addressZ = TextureAddress::Wrap;
    // tile 데이터 텍스처 용량 = 프레임 최대 tile 수 × 이 값(1..프레임 수로 자름 — UE
    // StreamingPoolSizeFactor).
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced) float streamingPoolSizeFactor = 3.0f;
    // 재생 중 앞뒤로 미리 받을 프레임 수와 거리마다 줄이는 mip 비율·추가 비율(백분율 — UE
    // NumberOfPrefetchFrames·PrefetchPercentageStepSize·PrefetchPercentageBias).
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced) int32 prefetchFrameCount = 3;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced) float prefetchPercentageStepSize = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced) float prefetchPercentageBias = 20.0f;
    // 프레임 쿠킹 데이터다(쿠킹이 채운다 — 에디터 패키지에서는 비어 있다).
    ROCKS_PROPERTY() Array<SparseVolumeTextureFrameData> frames;
};

// 프레임 하나의 SVT다(UE UStaticSparseVolumeTexture).
ROCKS_CLASS()
class ROCKS_TEXTURE_API StaticSparseVolumeTexture final : public SparseVolumeTexture {
    ROCKS_GENERATED_BODY()

public:
    using SparseVolumeTexture::SparseVolumeTexture;
};

// 프레임 여럿의 SVT다(UE UAnimatedSparseVolumeTexture — 미리보기 프레임은 에디터 데이터).
ROCKS_CLASS()
class ROCKS_TEXTURE_API AnimatedSparseVolumeTexture final : public SparseVolumeTexture {
    ROCKS_GENERATED_BODY()

public:
    using SparseVolumeTexture::SparseVolumeTexture;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture") int32 previewFrameIndex = 0;
#endif
};

} // namespace rocks
