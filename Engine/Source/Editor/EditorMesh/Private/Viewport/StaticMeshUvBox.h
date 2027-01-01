#pragma once

#include "LightmapUvMarks.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// UV 공간의 변 하나다.
struct StaticMeshUvEdge {
    Vec2 a{};
    Vec2 b{};
};

// UV 채널 하나를 펴서 그리는 정사각형이다(Docs/Design/MeshEditor 16.6절 8 — UE DrawUVs). UV (0,
// 0)이 왼쪽 위이고, 둘레의 한 픽셀은 테두리다. 화면 글과 따로 된 요소라 카메라가 움직여 글이
// 바뀌어도 변을 다시 그리지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   box->SetEdges(Move(edges), Move(selected));
class StaticMeshUvBox final : public ui::Element {
    ROCKS_UI_ELEMENT(StaticMeshUvBox, Element)

public:
    explicit StaticMeshUvBox(Allocator& allocator) noexcept;

    // 테두리의 두께다. 상자의 변은 이 요소보다 두 배만큼 작다.
    static constexpr float Border = 1.0f;

    // 그릴 변이다. selected는 edges 위에 노랗게 그린다.
    void SetEdges(Array<StaticMeshUvEdge>&& edges, Array<StaticMeshUvEdge>&& selected) noexcept;
    // 고른 변만 바꾼다.
    void SetSelected(Array<StaticMeshUvEdge>&& selected) noexcept;

    // 변 아래에 빨갛게 칠할 자리다(잘못된 라이트맵 texel). 변을 바꿔도 남는다.
    void SetMarks(Array<LightmapUvMark>&& marks) noexcept;
    // 칠한 자리를 보이거나 감춘다. 감춰도 남는다.
    void ShowMarks(bool shown) noexcept;

    // 보이는 자리다. 감췄으면 비어 있다.
    Span<const LightmapUvMark> Marks() const noexcept {
        return marksShown_ ? marks_.View() : Span<const LightmapUvMark>();
    }

    Span<const StaticMeshUvEdge> Edges() const noexcept {
        return edges_.View();
    }

    Span<const StaticMeshUvEdge> Selected() const noexcept {
        return selected_.View();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> PaintMarks(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintEdges(ui::PaintList& list, int32 layer, Span<const StaticMeshUvEdge> edges,
                            bool selected) const noexcept;

    Allocator& allocator_;
    Array<LightmapUvMark> marks_;
    bool marksShown_ = true;
    Array<StaticMeshUvEdge> edges_;
    Array<StaticMeshUvEdge> selected_;
};

} // namespace rocks::editor
