#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 셀의 먼 모습을 만드는 방법이다(UE EHLODLayerType — Docs/Design/Hlod 2.1절).
ROCKS_ENUM()
enum class HlodLayerKind : uint8 {
    // 소스 메시를 가장 낮은 LOD의 인스턴스로 묶는다. 메모리가 가장 적게 늘어 가까운 단계에 맞다.
    Instances = 0,
    // 소스의 삼각형을 한 메시로 모은다.
    Merge = 1,
    // 모은 메시를 줄이고 머티리얼을 굽는다.
    Simplify = 2,
    // 소스를 닫힌 껍데기 하나로 감싸고 머티리얼을 굽는다. 가장 먼 단계에 맞다.
    Wrap = 3,
    // 이름으로 등록한 빌더가 만든다(HlodLayerAsset::customBuilder).
    Custom = 4
};

} // namespace rocks
