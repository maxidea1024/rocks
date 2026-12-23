#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <TerrainTools/Region/TerrainRegionPasteOptions.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainRegionClip;

// 복사한 영역을 붙이는 붓이다(Docs/Design/Terrain 8.9.7절). 만들 때의 edit layer, 복사본, 상자를
// 끝까지 쓴다. Region 붓은 누름 하나에 한 번만 붙인다. 이 지형의 목록에 없는 칠 layer가 있으면 처음
// 붙일 때 Warning을 한 번 남긴다.
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainPasteEffect final : public TerrainBrushEffect {
public:
    // clip은 null이면 안 된다(계약).
    TerrainPasteEffect(TerrainToolTarget& target, SharedPtr<const TerrainRegionClip> clip,
                       const TerrainRegionPasteOptions& options) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    void WarnMissingLayers() const noexcept;

    TerrainToolTarget& target_;
    Guid terrainGuid_;
    Guid layerGuid_;
    SharedPtr<const TerrainRegionClip> clip_;
    TerrainRegionPasteOptions options_;
    bool isApplied_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
