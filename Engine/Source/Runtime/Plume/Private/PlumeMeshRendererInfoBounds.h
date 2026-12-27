#pragma once

namespace rocks {

// mesh 렌더러 정보 포트의 메시 원소 경계 하나다(9.14.3절 — 확장 경계 × scale을 float로 바꾼 값,
// 경계를 얻지 못한 원소는 0).
struct PlumeMeshRendererInfoBounds {
    float min[3] = {};
    float max[3] = {};
};

} // namespace rocks
