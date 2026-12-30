#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainPaintStroke.h>

namespace rocks {

class TerrainToolTarget;

// 붓 아래 component의 허용 목록에 칠 layer를 더하거나 빼는 붓이다(Docs/Design/Terrain 8.10.3절 —
// UE FLandscapeToolStrokePaint의 bIsAllowListMode). 값은 칠하지 않는다. 뺄 때는 만들 때의 edit
// layer에 칠한 그 layer도 지운다.
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainAllowListEffect final : public TerrainBrushEffect {
public:
    TerrainAllowListEffect(TerrainToolTarget& target, const AssetId& layerInfo,
                           bool isAllowed) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    TerrainToolTarget& target_;
    // 만들 때의 지형과 edit layer다.
    Guid terrainGuid_;
    Guid layerGuid_;
    AssetId layerInfo_;
    bool isAllowed_;
    // 붓이 덮는 component를 찾는 데만 쓴다.
    TerrainPaintStroke stroke_;
    Array<ObjectHandle> components_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
