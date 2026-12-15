#pragma once

#include <Meta/Annotations.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>

namespace rocks {

// 절차 edit layer의 기반이다(Docs/Design/Terrain 5.2절 — UE ULandscapeEditLayerProcedural,
// L/Classes/LandscapeEditLayer.h:429–444). 스크립트 brush(TN15)가 내용을 만들고 도구로는 고치지
// 않는다. 대상 종류·데이터 저장·여럿·기본 이름은 하위 클래스가 정한다.
//
// 능력: 도구 편집·위 layer 합침 받기·아래로 합치기·스크립트 brush는 거짓.
//
// 사용 예: class MyProceduralLayer final : public TerrainProceduralLayer { ... };
ROCKS_CLASS(Abstract)
class ROCKS_TERRAIN_API TerrainProceduralLayer : public TerrainEditLayer {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainProceduralLayer(Allocator& allocator) noexcept : TerrainEditLayer(allocator) {
    }

    bool SupportsEditingTools() const noexcept override;
    bool SupportsBeingCollapsedAway() const noexcept override;
    bool SupportsCollapsingTo() const noexcept override;
    bool SupportsScriptBrushes() const noexcept override;
};

} // namespace rocks
