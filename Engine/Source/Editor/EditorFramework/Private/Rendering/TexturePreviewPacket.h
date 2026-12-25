#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Meta/LaneTransfer.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/RenderHandle.h>

namespace rocks::editor {

class TexturePreviewLaneRenderer;

// 렌더 타깃 하나를 텍스처 하나로 채우는 그리기다(TextureEditor 7.2절).
struct TexturePreviewDraw {
    render::RenderHandle target;
    render::RenderHandle texture;
    // 셰이더 엔트리 자리다(TexturePreviewKindAt).
    uint32 kind = 0;
    render::TextureInspectorConstants constants;
    render::TexturePreviewBackgroundConstants background;
};

// 한 프레임의 텍스처 미리보기 packet이다. draws는 그 slot의 프레임 arena에 있다.
struct TexturePreviewPacket {
    TexturePreviewLaneRenderer* renderer = nullptr;
    Span<const TexturePreviewDraw> draws;
};

} // namespace rocks::editor

ROCKS_LANE_TRANSFERABLE(rocks::editor::TexturePreviewPacket);
