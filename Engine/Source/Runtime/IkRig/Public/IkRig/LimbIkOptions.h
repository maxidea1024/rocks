#pragma once

#include <Base/Types.h>
#include <IkRig/IkAxis.h>
#include <Meta/Annotations.h>

namespace rocks {

// 팔다리 하나를 푸는 방법이다(Docs/Design/IkRig 3.2절의 표 — UE FLimbSolverSettings). 거리는 cm,
// 각은 도다.
ROCKS_STRUCT()
struct LimbIkOptions {
    ROCKS_GENERATED_BODY()

    // 끝이 목표에 이만큼 가까우면 닿은 것이다.
    ROCKS_PROPERTY(Edit, Category = "Limb", Min = 0, Units = "Centimeters")
    float reachPrecision = 0.01f;

    // 본이 셋일 때 쓴다. 무릎이 도는 시작 본의 축이다. 다리가 거의 곧아서 굽은 쪽을 알 수 없을 때
    // 굽을 방향을 정한다.
    ROCKS_PROPERTY(Edit, Category = "Limb") IkAxis hingeAxis = IkAxis::None;

    // 아래는 본이 넷 이상일 때 쓴다. 되풀이하는 수다.
    ROCKS_PROPERTY(Edit, Category = "Limb", Min = 0, Max = 100) int32 maxIterations = 12;
    // 이웃한 두 본이 minRotationAngle보다 좁게 접히지 않게 한다(0–90).
    ROCKS_PROPERTY(Edit, Category = "Limb") bool limitsRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Limb", Min = 0, Max = 90, Units = "Degrees",
                   EnableIf = "limitsRotation")
    float minRotationAngle = 15.0f;
    // 앞뒤로 당긴 결과의 평균을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Limb") bool averagesPull = true;
    // 0이면 발, 1이면 엉덩이 쪽을 먼저 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Limb", Min = 0, Max = 1) float pullDistribution = 0.5f;
    // 사슬을 접을 때 한 번에 옮기는 정도다(0–1). 크면 빨리 닿지만 본이 뒤집힐 수 있다.
    ROCKS_PROPERTY(Edit, Category = "Limb", Min = 0, Max = 1) float reachStepAlpha = 0.7f;
};

} // namespace rocks
