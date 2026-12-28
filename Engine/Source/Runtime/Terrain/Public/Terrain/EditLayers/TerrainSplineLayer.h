#pragma once

#include <Meta/Annotations.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>

namespace rocks {

// 지형 spline이 래스터로 채우는 edit layer다(Docs/Design/Terrain 5.2절·6장 — UE
// ULandscapeEditLayerSplines, L/Classes/LandscapeEditLayer.h:449–467, LandscapeEditLayer.cpp:
// 426–429). 높이 alpha 평면에 올림·내림 마커와 alpha를 갖고 LegacyAlphaBlend로 섞는다(UE
// AlphaBlend). alpha 필드는 쓰지 않는다(늘 1 — UE SupportsAlphaForTargetType 거짓).
//
// 능력: 대상 셋 모두·데이터 저장·아래로 합치기는 참, 도구 편집·여럿·위 layer 합침 받기·스크립트
// brush는 거짓.
//
// 사용 예: if (layer.HeightBlendMode() == TerrainHeightBlendMode::LegacyAlphaBlend) { ... }
ROCKS_CLASS(DisplayName = "Splines", Help = "Special edit layer for terrain splines")
class ROCKS_TERRAIN_API TerrainSplineLayer final : public TerrainEditLayer {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainSplineLayer(Allocator& allocator) noexcept : TerrainEditLayer(allocator) {
    }

    bool SupportsTargetType(TerrainToolTargetType type) const noexcept override;
    bool NeedsPersistentTextures() const noexcept override;
    bool SupportsEditingTools() const noexcept override;
    bool SupportsMultiple() const noexcept override;
    bool SupportsBeingCollapsedAway() const noexcept override;
    bool SupportsCollapsingTo() const noexcept override;
    bool SupportsScriptBrushes() const noexcept override;
    StringView DefaultName() const noexcept override;
    bool SupportsAlphaForTargetType(TerrainToolTargetType type) const noexcept override;
    TerrainHeightBlendMode HeightBlendMode() const noexcept override;
};

} // namespace rocks
