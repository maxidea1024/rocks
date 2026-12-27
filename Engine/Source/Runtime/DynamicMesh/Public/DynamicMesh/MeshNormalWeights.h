#pragma once

namespace rocks {

// 한 점에 모이는 삼각형의 법선을 섞는 무게다(UE FMeshNormals의 bWeightByArea, bWeightByAngle). 둘
// 다 켜면 곱하고, 둘 다 끄면 삼각형마다 같다.
struct MeshNormalWeights {
    // 넓은 면이 이긴다. 모서리를 둥글린 상자의 큰 면이 평평하게 보인다.
    bool byArea = true;
    // 그 점에서 벌어진 각이다. 이것만 켜면 면을 어떻게 삼각형으로 나누었는지에 결과가 달라지지
    // 않는다. 넓이도 켜면 잘게 나눈 면의 무게가 줄어든다.
    bool byAngle = true;
};

} // namespace rocks
