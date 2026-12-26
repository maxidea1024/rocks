#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 수치 하나에 붙은 변경 가운데 무엇을 셀지다(Docs/Design/Abilities 2.4절).
// AttributeSet::StackRule이 정한다.
ROCKS_ENUM(ScriptType)
enum class AttributeStackRule : uint8 {
    // 모두 센다.
    All,
    // 값을 줄이는 변경은 가장 많이 줄이는 하나만, 늘리는 변경은 모두 센다(UE
    // MostNegativeMod_AllPositiveMods). 느려짐이 겹쳐도 가장 센 것만 듣는 이동 속도에 쓴다.
    // 줄이는지는 변경 하나를 바탕값에 혼자 셈해 본 차이로 정한다.
    MostNegativeAndAllPositive,
};

} // namespace rocks
