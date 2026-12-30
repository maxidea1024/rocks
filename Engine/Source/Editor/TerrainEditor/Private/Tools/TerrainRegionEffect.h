#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Core/Memory/SharedPtr.h>
#include <TerrainTools/World/TerrainRegionChange.h>

namespace rocks {

class TerrainRegionRecord;
class TerrainToolTarget;

// 선택 영역을 칠하는 붓이다(Docs/Design/Terrain 8.9.6절). 처음 바꿀 때 undo 단계를 기록하고, 그
// 뒤에는 새로 건드리는 칸의 앞 값만 그 단계에 더한다. 지형 자료를 바꾸지 않으므로 sink를 쓰지
// 않는다.
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainRegionEffect final : public TerrainBrushEffect {
public:
    explicit TerrainRegionEffect(TerrainToolTarget& target) noexcept;
    ~TerrainRegionEffect() override;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

private:
    TerrainToolTarget& target_;
    // 기록한 단계와 함께 쥔다. 아직 바꾼 것이 없으면 비어 있다.
    SharedPtr<TerrainRegionRecord> record_;
    TerrainRegionChange change_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
