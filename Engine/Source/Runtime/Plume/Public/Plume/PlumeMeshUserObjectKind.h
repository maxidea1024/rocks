#pragma once

#include <Base/Types.h>

namespace rocks {

// Mesh 렌더러 User 객체 리더 원소의 종류다(PlumeMeshUserObjectIndex — Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.5절). 원소 차례는 메시 원소들의 meshUser가 먼저, 그
// 뒤에 덮어쓰기의 materialUser다.
enum class PlumeMeshUserObjectKind : uint8 {
    // 메시 원소의 meshUser다.
    Mesh = 0,
    // 섹션 머티리얼 덮어쓰기의 materialUser다.
    Material = 1,
};

} // namespace rocks
