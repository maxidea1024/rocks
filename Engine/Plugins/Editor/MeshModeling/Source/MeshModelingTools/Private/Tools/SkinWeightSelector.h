#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshOperations/MeshElementKind.h>
#include <MeshOperations/MeshElementPicker.h>
#include <MeshOperations/MeshElementSelection.h>
#include <MeshOperations/MeshSelectionAction.h>

namespace rocks {

class DynamicMesh;

} // namespace rocks

namespace rocks::editor {

class SceneViewElements;
struct EditSkinWeightsToolSettings;
struct SkinWeightView;

// 가중치를 고칠 정점, 모서리, 면을 고르고 그린다(Docs/Design/MeshModeling 7.2절, 7.8절 — UE
// UPolygonSelectionMechanic). 누름과 되돌리기는 모른다. 실패한 함수는 고른 것을 그대로 둔다. 셸 UI
// 스레드 전용이다.
//
// 사용 예(네모를 끈다):
//   (void)selector.BeginMarquee(from);
//   (void)selector.DragMarquee(view, to, MeshElementKind::Edge, MeshSelectionAction::Add);
//   selector.EndMarquee();
class SkinWeightSelector {
public:
    explicit SkinWeightSelector(Allocator& allocator) noexcept;

    // mesh는 이 객체보다 오래 살고 이웃이 바뀌지 않는다. 오류: 할당 실패.
    Result<void> Start(const DynamicMesh& mesh) noexcept;

    const MeshElementSelection& Selection() const noexcept {
        return selection_;
    }
    // 고른 요소의 정점이다. 작은 번호가 먼저다.
    Span<const uint32> Vertices() const noexcept {
        return vertices_.View();
    }
    // selection으로 바꾼다. 오류: 할당 실패.
    Result<void> Set(const MeshElementSelection& selection) noexcept;

    // action이면 잡힐 종류다. 고른 것에 더하거나 뺄 때는 고른 것의 종류다.
    MeshElementKind KindFor(MeshElementKind element, MeshSelectionAction action) const noexcept;
    // pixel(물리 픽셀)에서 맞은 것을 고른 것에 합친다. addsLoop면 앞서 누른 정점에서 이어지는
    // 고리도 더한다. 오류: 할당 실패.
    Result<void> Click(const SkinWeightView& view, const Vec2d& pixel, MeshElementKind element,
                       MeshSelectionAction action, bool addsLoop) noexcept;

    // pixel에서 네모를 시작한다. 지금 고른 것을 기억한다. 오류: 할당 실패.
    Result<void> BeginMarquee(const Vec2d& pixel) noexcept;
    // 네모에 걸친 것을 시작할 때 고른 것에 합친다. 오류: 할당 실패.
    Result<void> DragMarquee(const SkinWeightView& view, const Vec2d& pixel,
                             MeshElementKind element, MeshSelectionAction action) noexcept;
    void EndMarquee() noexcept;
    bool HasMarquee() const noexcept {
        return marquee_.HasValue();
    }

    // pixel에서 잡힐 것을 올린 것으로 보인다. 오류: 할당 실패.
    Result<void> Hover(const SkinWeightView& view, const Vec2d& pixel, MeshElementKind element,
                       MeshSelectionAction action) noexcept;
    void ClearHover() noexcept {
        hovered_.Clear();
    }

    // 고른 것과 element의 요소, 올린 것, 네모를 그린다. 오류: 할당 실패.
    Result<void> DrawElements(const SkinWeightView& view, MeshElementKind element,
                              SceneViewElements& out) const noexcept;
    // 면 묶음의 경계선을 그린다. 오류: 할당 실패.
    Result<void> DrawGroupEdges(const SkinWeightView& view,
                                const EditSkinWeightsToolSettings& settings,
                                SceneViewElements& out) const noexcept;

private:
    struct Marquee {
        Vec2d from{};
        Vec2d to{};
    };

    // next_를 고른 것으로 한다.
    Result<void> TakeNext() noexcept;
    // vertex를 눌렀다. 앞서 누른 다른 정점을 준다.
    uint32 NoteClicked(uint32 vertex) noexcept;
    Result<void> AddLoop(uint32 from, uint32 to) noexcept;
    Result<void> DrawSelection(const SkinWeightView& view, SceneViewElements& out) const noexcept;
    Result<void> DrawHover(const SkinWeightView& view, SceneViewElements& out) const noexcept;
    Result<void> DrawMarquee(const SkinWeightView& view, SceneViewElements& out) const noexcept;

    const DynamicMesh* mesh_ = nullptr;
    MeshElementPicker picker_;
    MeshElementSelection selection_;
    // 실패해도 고른 것이 그대로이도록 여기서 먼저 만든다.
    MeshElementSelection next_;
    MeshElementSelection marqueeStart_;
    Array<uint32> vertices_;
    Array<uint32> nextVertices_;
    Array<uint32> hits_;
    Array<uint32> loop_;
    Array<uint32> hovered_;
    MeshElementKind hoveredKind_ = MeshElementKind::Vertex;
    Array<uint32> groupEdges_;
    Optional<Marquee> marquee_{};
    // 마지막으로 누른 정점과 그 앞에 누른 다른 정점이다. 없으면 InvalidMeshId다.
    uint32 clicked_ = 0;
    uint32 clickedBefore_ = 0;
};

} // namespace rocks::editor
