#pragma once

#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderSplineMeshDesc.h>

namespace rocks::render {

// 스플라인 메시의 곡선을 바꾼다(56.2절). 인스턴스를 다시 만들지 않아 그 프레임의 velocity가 휘는
// 움직임을 담는다. localBounds는 새로 휜 상자다.
struct RenderSplineMeshUpdate {
    RenderInstanceId id;
    RenderSplineMeshDesc splineMesh;
    RenderLocalBounds localBounds;
};

} // namespace rocks::render
