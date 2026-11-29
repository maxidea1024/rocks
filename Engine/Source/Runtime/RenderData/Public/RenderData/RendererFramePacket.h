#pragma once

#include <Core/Containers/Span.h>
#include <Meta/LaneTransfer.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

// 렌더러 프레임 packet이다(Docs/Design/Renderer 22.2절). 게임 lane이 프레임 arena에 목록을 두고
// RenderLane::SubmitFrame으로 넘긴다. 장면 하나에 view 여럿(5.1절 ViewSet)이다.
namespace rocks::render {

struct RendererFramePacket {
    RenderSceneId scene;
    SceneChangeList changes;
    Span<const ViewDesc> views;
};

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::RendererFramePacket);
