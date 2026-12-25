#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <TerrainTools/Region/TerrainRegionPasteOptions.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainRegionClip;

// 복사한 영역을 붙이는 붓이다(Docs/Design/Terrain 8.9.7절). 만들 때의 edit layer, 복사본, 상자를
// 끝까지 쓴다. Region 붓은 누름 하나에 한 번만 붙인다. 처음 붙일 때 fills의
// layer info를 이름만 있는 칠 layer에 넣는다(UE). 그래도 이 지형의 목록에 없는 칠 layer가 있으면
// Warning을 한 번 남긴다.
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainPasteEffect final : public TerrainBrushEffect {
public:
    // clip은 null이면 안 된다(계약). fills는 layer info가 없는 칠 layer의 이름과 거기에 넣을 layer
    // info다.
    TerrainPasteEffect(TerrainToolTarget& target, SharedPtr<const TerrainRegionClip> clip,
                       const TerrainRegionPasteOptions& options,
                       Array<TerrainCreateTargetLayer> fills) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    // 이름만 있는 칠 layer에 layer info를 넣는다. 그사이 채워졌거나 없어진 것은 건너뛴다.
    Result<void> FillLayers(TerrainChangeSink& sink) noexcept;
    void WarnMissingLayers() const noexcept;

    TerrainToolTarget& target_;
    Guid terrainGuid_;
    Guid layerGuid_;
    SharedPtr<const TerrainRegionClip> clip_;
    TerrainRegionPasteOptions options_;
    Array<TerrainCreateTargetLayer> fills_;
    bool isApplied_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
