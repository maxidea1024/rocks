#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <TerrainTools/World/TerrainSculptStroke.h>
#include <TerrainTools/World/TerrainSculptTool.h>

namespace rocks {

class TerrainLayerHardnessSource;
class TerrainToolTarget;

// 높이를 고치는 붓이다(Docs/Design/Terrain 8.9.3절). 만들 때의 edit layer를 끝까지 쓴다.
//
// 수명: target과 hardness를 빌린다. 게임 스레드 전용이다.
class TerrainSculptEffect final : public TerrainBrushEffect {
public:
    // hardness는 Erosion이 칠 layer의 단단함을 묻는 소스다.
    TerrainSculptEffect(TerrainToolTarget& target, TerrainSculptTool tool,
                        TerrainLayerHardnessSource& hardness) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    TerrainToolTarget& target_;
    TerrainSculptTool tool_;
    TerrainSculptStroke stroke_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
