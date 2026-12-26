#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/DynamicMeshColorMode.h>
#include <DynamicMeshFramework/DynamicMeshTangentMode.h>
#include <DynamicMeshFramework/DynamicMeshVertexColorSpace.h>

namespace rocks::detail {

// 편집 메시를 어떻게 그리는가(Docs/Design/DynamicMesh 6.4절). 함수들은 메시를 고치지 않는다.
struct DynamicMeshDrawOptions {
    DynamicMeshTangentMode tangents = DynamicMeshTangentMode::FromMesh;
    DynamicMeshColorMode colorMode = DynamicMeshColorMode::None;
    DynamicMeshVertexColorSpace colorSpace = DynamicMeshVertexColorSpace::Unchanged;
    // colorMode가 Constant일 때의 색이다.
    Color constantColor{255, 255, 255, 255};
    bool flatShading = false;
    bool twoSided = false;

    // 참인 삼각형은 보조 구간으로 간다. 삼각형마다 한 번 부른다.
    Delegate<bool(const DynamicMesh&, uint32)> isSecondary;
    // 삼각형의 색이다. 정점 색과 colorMode보다 앞선다.
    Delegate<Color(const DynamicMesh&, uint32)> triangleColor;
    // 메시의 정점 색을 바꾼 뒤 colorSpace를 적용한다.
    Delegate<LinearColor(const LinearColor&)> remapColor;
};

} // namespace rocks::detail
