#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <VirtualTextureEditor/VirtualTextureVolumeProblem.h>

namespace rocks::editor {

// 볼륨이 덮어야 할 자리와, 찾는 동안 알아낸 것이다.
struct VirtualTextureVolumeFit {
    // None이 아니면 아래 변환은 뜻이 없다.
    VirtualTextureVolumeProblem problem = VirtualTextureVolumeProblem::None;
    // 볼륨의 월드 변환이다. 원점이 가장 작은 구석이고 크기가 배율이다.
    Transform world;
    // 같은 것을 부모 기준으로 바꾼 값이다.
    Transform relative;
    // 크기를 알아내지 못해 세지 않은 메시 에셋의 수다.
    usize unreadMeshes = 0;
    // 지형에 맞춘 볼륨이 범위를 다 덮는지, 지형의 모든 정점에 texel이 있는지다. 지형에 맞추지
    // 않았으면 둘 다 참이다.
    bool coversBounds = true;
    bool hasTexelPerVertex = true;
};

} // namespace rocks::editor
