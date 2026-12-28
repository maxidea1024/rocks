#pragma once

#include <Meta/Annotations.h>
#include <Terrain/EditLayers/TerrainProceduralLayer.h>

namespace rocks {

// 패치(TerrainPatchComponent)를 섞는 edit layer다(Docs/Design/Terrain 15장 — UE
// ULandscapePatchEditLayer). 데이터를 저장하지 않는다. 병합할 때 이 layer에 붙은 패치를 순서대로
// 하나씩 계산해 AlphaBlend로 섞는다. 패치가 없으면 지형을 바꾸지 않는다.
//
// 능력: 대상 셋 모두와 여럿은 참, 데이터 저장, 도구 편집, 합치기, 스크립트 brush는 거짓이다. 맨
// 아래가 아니면 Collapse All은 할 수 있다: 패치가 만든 모양이 아래 layer에 굳는다.
//
// 사용 예:
//   auto layer = CreateTerrainEditLayer(world, terrain, ObjectTypeIdOf<TerrainPatchLayer>(), {},
//                                       settings, sink);
ROCKS_CLASS(DisplayName = "Patches",
            Help = "Edit layer that blends the terrain patches placed in the level")
class ROCKS_TERRAIN_API TerrainPatchLayer final : public TerrainProceduralLayer {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainPatchLayer(Allocator& allocator) noexcept : TerrainProceduralLayer(allocator) {
    }

    bool SupportsTargetType(TerrainToolTargetType type) const noexcept override;
    bool NeedsPersistentTextures() const noexcept override;
    bool SupportsMultiple() const noexcept override;
    StringView DefaultName() const noexcept override;
    TerrainHeightBlendMode HeightBlendMode() const noexcept override;
};

} // namespace rocks
