#pragma once

#include <Meta/Annotations.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>

namespace rocks {

// 편집 도구로 고치는 표준 edit layer다(Docs/Design/Terrain 5.2절 — UE ULandscapeEditLayer,
// L/Classes/LandscapeEditLayer.h:409–423·LandscapeEditLayer.cpp:419–422). 높이는 상대값(32768 =
// 0)이고 Additive로 섞는다. 새 지형은 이 layer 하나("Layer")로 시작한다.
//
// 능력: 대상 셋 모두, 데이터 저장, 도구 편집, 여럿, 위 layer 합침 받기, 아래로 합치기, 스크립트
// brush — 모두 참.
//
// 사용 예: const bool editable = layer.SupportsEditingTools() && !layer.locked;
ROCKS_CLASS(DisplayName = "Standard", Help = "Standard edit layer")
class ROCKS_TERRAIN_API TerrainStandardLayer final : public TerrainEditLayer {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainStandardLayer(Allocator& allocator) noexcept : TerrainEditLayer(allocator) {
    }

    bool SupportsTargetType(TerrainToolTargetType type) const noexcept override;
    bool NeedsPersistentTextures() const noexcept override;
    bool SupportsEditingTools() const noexcept override;
    bool SupportsMultiple() const noexcept override;
    bool SupportsBeingCollapsedAway() const noexcept override;
    bool SupportsCollapsingTo() const noexcept override;
    bool SupportsScriptBrushes() const noexcept override;
    StringView DefaultName() const noexcept override;
};

} // namespace rocks
