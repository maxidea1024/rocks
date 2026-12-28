#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <Terrain/Patches/TerrainPatchTextureChannel.h>

namespace rocks {

class TerrainTexturePatch;

// 텍스처 패치의 소스를 Internal로 바꿀 때 내부 데이터를 만든다(Docs/Design/Terrain 15.9절 — UE
// TransitionSourceMode). 텍스처가 null이면 평평한 데이터다. TerrainPatchData::MaxSize보다 큰
// 텍스처는 줄이고 Warning을 남긴다. 게임 스레드 전용이다.
//
// 실패: 텍스처를 읽지 못하면 TerrainPatchImageSource의 오류, 값 소스가 없으면 NotReady, 할당 실패.
class TerrainPatchDataMaker {
public:
    // patch는 이 객체보다 오래 살아야 한다.
    explicit TerrainPatchDataMaker(const TerrainTexturePatch& patch) noexcept;

    // 지금의 높이 부호화로 푼 heightmap 값이다. alpha가 있으면 텍스처의 그 channel도 담는다.
    Result<SharedPtr<const TerrainPatchData>>
    Heights(const AssetId& texture,
            const Optional<TerrainPatchTextureChannel>& alpha) const noexcept;

    // 텍스처의 channel 하나다. weight와 alpha에 쓴다.
    Result<SharedPtr<const TerrainPatchData>>
    Weights(const AssetId& texture, TerrainPatchTextureChannel channel,
            const Optional<TerrainPatchTextureChannel>& alpha) const noexcept;

private:
    Result<SharedPtr<const TerrainPatchImage>>
    ReadImage(const AssetId& texture, TerrainPatchImageChannel channel) const noexcept;

    // image를 담을 크기다. 줄이면 알린다.
    IntVec2 FitSize(const AssetId& texture, const TerrainPatchImage& image) const noexcept;

    // alpha channel의 값이다. alpha가 없으면 비었다.
    Result<Array<uint8>> ReadAlpha(const AssetId& texture,
                                   const Optional<TerrainPatchTextureChannel>& alpha,
                                   IntVec2 size) const noexcept;

    // 평평한 데이터의 크기다.
    IntVec2 FlatSize() const noexcept;

    const TerrainTexturePatch& patch_;
    // 붙은 지형의 정점 공간 → world다.
    Optional<Transform> frame_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
