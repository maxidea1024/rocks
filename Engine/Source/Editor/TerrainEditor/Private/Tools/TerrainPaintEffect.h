#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <TerrainTools/Paint/TerrainPaintTool.h>
#include <TerrainTools/World/TerrainPaintStroke.h>

namespace rocks {

class TerrainPaintLayerSource;
class TerrainToolTarget;
struct TerrainPaintRules;

// 칠 layer의 weight를 고치는 붓이다(Docs/Design/Terrain 8.10.3절). 만들 때의 edit layer와 칠
// layer를 끝까지 쓴다.
//
// 사용 예:
//   auto effect = UniquePtr<TerrainPaintEffect>::TryMake(allocator, target,
//   TerrainPaintTool::Paint,
//                                                        grass, rules);
//   auto collected = effect.Value()->CollectPeers(service.PaintLayers());
//   stroke.Begin(Move(effect.Value()), *hit, modifiers, values, paint, brush);
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainPaintEffect final : public TerrainBrushEffect {
public:
    TerrainPaintEffect(TerrainToolTarget& target, TerrainPaintTool tool, const AssetId& layerInfo,
                       const TerrainPaintRules& rules) noexcept;

    // Paint가 배타로 칠할 때 함께 내릴 layer를 모은다. 다른 도구면 아무 일도 없다. 누르기 전에 한
    // 번 부른다. 오류: 대상 지형이 없으면 NotFound, 할당 실패.
    Result<void> CollectPeers(TerrainPaintLayerSource& layers) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    TerrainToolTarget& target_;
    TerrainPaintTool tool_;
    AssetId layerInfo_;
    TerrainPaintStroke stroke_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
