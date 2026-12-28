#pragma once

#include <Base/Types.h>

namespace rocks::engine_plume_test {

// EffectFixture World의 LineBatchSubsystem 자리다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절 World 시험). None이면 넣지 않고, First·Last는
// subsystem 목록에서 PlumeWorldSubsystem 앞·뒤다(정리는 역순이라 해체 차례가 바뀐다).
enum class EffectFixtureLineBatch : uint8 {
    None,
    First,
    Last,
};

} // namespace rocks::engine_plume_test
