#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Font/PrebakedTextLayout.h>
#include <WorldIntegration/Meshes/SceneMesh.h>
#include <WorldText/TextRenderVerticalAlignment.h>

// 놓은 글을 월드의 평면 메시로 만든다(Docs/Design/Font 18.5절). 글자는 +X에서 볼 때 바로 읽히고,
// 읽는 방향이 -Y, 아래가 -Z다.
namespace rocks::detail {

// 놓은 칸을 메시로 옮기는 방법이다.
struct TextRenderPlacement {
    TextRenderVerticalAlignment verticalAlignment = TextRenderVerticalAlignment::TextBottom;
    Color color{255, 255, 255, 255};
    // 원점을 지나는 축으로 뒤집는다(음수 배율).
    bool flipsHorizontally = false;
    bool flipsVertically = false;

    // 한 축만 뒤집어 면이 도는 방향이 바뀐다.
    bool IsMirrored() const noexcept {
        return flipsHorizontally != flipsVertically;
    }
};

// 같은 페이지의 칸이 이어지는 구간이다. 번호가 메시 구간의 번호다.
struct TextRenderRun {
    uint32 page = 0;
    uint32 quadCount = 0;

    bool operator==(const TextRenderRun&) const noexcept = default;
};

// quads를 페이지가 바뀔 때마다 나눈다. 순서는 글자의 순서 그대로다: 겹친 반투명 글자가 덮는 차례가
// 달라지지 않는다. 오류: 할당 실패. 그때 out은 비어 있다.
ROCKS_WORLDTEXT_API Result<void> CollectTextRenderRuns(Span<const PrebakedTextQuad> quads,
                                                       Array<TextRenderRun>& out) noexcept;

// 칸마다 정점 넷이다(왼쪽 위, 오른쪽 위, 왼쪽 아래, 오른쪽 아래). 오류: 할당 실패. 그때 out은
// 비어 있다.
ROCKS_WORLDTEXT_API Result<void> BuildTextRenderVertices(const PrebakedTextLayout& layout,
                                                         const TextRenderPlacement& placement,
                                                         Array<SceneMeshVertex>& out) noexcept;

// layout의 메시다. 칸이 없으면 null이다. 오류: SceneMesh::TryCreate의 오류(유한하지 않은 자리
// InvalidArgument, 너무 큼 CapacityExceeded), 할당 실패.
ROCKS_WORLDTEXT_API Result<SharedPtr<SceneMesh>>
BuildTextRenderMesh(const PrebakedTextLayout& layout, Span<const TextRenderRun> runs,
                    const TextRenderPlacement& placement) noexcept;

// 글의 지역 상자다. 정렬에 쓴 상자(줄의 폭과 높이)와 칸들을 모두 담는다. 줄이 없으면 빈 상자다.
ROCKS_WORLDTEXT_API Box<double> TextRenderBounds(const PrebakedTextLayout& layout,
                                                 PrebakedTextAlignment alignment,
                                                 const TextRenderPlacement& placement) noexcept;

} // namespace rocks::detail
