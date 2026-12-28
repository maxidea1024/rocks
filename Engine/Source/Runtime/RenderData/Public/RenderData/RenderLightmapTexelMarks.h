#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightmapTexelMark.h>

namespace rocks::render {

// 상태를 줄 수 있는 atlas의 한 변이다.
inline constexpr uint32 RenderLightmapTexelMaxSize = 16384;
// 장면 하나의 상태가 쓰는 버퍼의 상한이다(버퍼 하나의 크기로 GLES가 보장하는 값). 장치의 typed 버퍼
// 원소 한도가 더 작으면 그것이 상한이다. 넘는 atlas부터는 화면에서 "모름"이다.
inline constexpr uint64 RenderLightmapTexelMaxBufferBytes = uint64{128} * 1024 * 1024;

// atlas 하나의 texel 상태다(Docs/Design/Ignis 14.19.6절). 편집기가 만들어
// SceneChangeList::lightmapTexelMarks로 넘긴다. Span의 메모리는 packet이 적용될 때까지만 산다.
//
// 사용 예:
//   render::RenderLightmapTexelMarks marks;
//   marks.atlas = atlasId;
//   marks.width = 256;
//   marks.height = 128;
//   marks.words = packed.View();   // RenderLightmapTexelWordCount(256, 128)개, 행 우선
struct RenderLightmapTexelMarks {
    // 살아 있지 않아도 된다. 그 번호를 쓰는 인스턴스가 없으면 아무도 읽지 않는다.
    RenderLightmapAtlasId atlas;
    // RenderLightmapAtlasDesc의 크기와 같아야 한다. 다르면 화면에서 "모름"이다.
    uint32 width = 0;
    uint32 height = 0;
    Span<const uint32> words;
};

} // namespace rocks::render
