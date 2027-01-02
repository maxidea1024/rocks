#pragma once

#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 편집 중인 스킨 메시를 그릴 자세다(Docs/Design/MeshModeling 3.2절). 값은 부르는 쪽의 것이다.
struct MeshPose {
    // 메시 본의 차례다. 기준 자세의 위치를 지금 자세로 옮기는 행렬이다(ComputeSkinningMatrices에
    // 모든 본을 담은 bone map을 준 결과). 비면 본을 따르지 않는다.
    Span<const SkinningMatrix> bones;
    // MeshAttributes의 morph 층 차례다. 짧으면 나머지는 0이다.
    Span<const float> morphWeights;
};

} // namespace rocks
