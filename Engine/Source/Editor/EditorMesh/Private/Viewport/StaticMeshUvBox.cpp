#include "StaticMeshUvBox.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace static_mesh_uv_box_file {

namespace {

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Yellow{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor UvBackground{0.0f, 0.0f, 0.0f, 0.4f};
constexpr LinearColor UvBorder{0.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor UvUnselected{0.4f, 0.4f, 0.4f, 1.0f};
constexpr LinearColor UvOutside{0.6f, 0.0f, 0.0f, 1.0f};

// 0–1을 벗어났다고 보는 여유다(UE DrawUVs Fudge).
constexpr float UvSlack = 1.0f / 1024.0f;
constexpr float UvLineThickness = 1.0f;
constexpr float SelectedUvLineThickness = 2.0f;

// 변 하나는 삼각형 둘이다. 한 번에 넘기는 정점 수의 상한을 지킨다.
constexpr usize EdgeVertices = 6;
constexpr usize ChunkEdges = 10000;
static_assert(ChunkEdges * EdgeVertices <= ui::MaxPaintLinePoints);

bool IsInside(const Vec2& uv) noexcept {
    return uv.x >= -UvSlack && uv.x <= 1.0f + UvSlack && uv.y >= -UvSlack && uv.y <= 1.0f + UvSlack;
}

// start에서 end까지 두께 thickness의 네모를 out에 쓴다. 길이가 없으면 거짓이다.
bool WriteEdge(Vec2 start, Vec2 end, float thickness, Vec2* out) noexcept {
    const Vec2 along = end - start;
    const float length = math::Sqrt(along.x * along.x + along.y * along.y);
    if (!(length > 0.0f) || !math::IsFinite(length)) {
        return false;
    }

    const float half = thickness * 0.5f / length;
    const Vec2 side{-along.y * half, along.x * half};
    out[0] = start + side;
    out[1] = end + side;
    out[2] = end - side;
    out[3] = start + side;
    out[4] = end - side;
    out[5] = start - side;
    return true;
}

} // namespace

} // namespace static_mesh_uv_box_file

using namespace static_mesh_uv_box_file;

StaticMeshUvBox::StaticMeshUvBox(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), edges_(allocator), selected_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

void StaticMeshUvBox::SetEdges(Array<StaticMeshUvEdge>&& edges,
                               Array<StaticMeshUvEdge>&& selected) noexcept {
    edges_ = Move(edges);
    selected_ = Move(selected);
    InvalidatePaint();
}

void StaticMeshUvBox::SetSelected(Array<StaticMeshUvEdge>&& selected) noexcept {
    selected_ = Move(selected);
    InvalidatePaint();
}

Vec2 StaticMeshUvBox::ComputeDesiredSize(float) const noexcept {
    // 부모가 남는 자리의 짧은 변에 맞춰 놓는다.
    return {};
}

Result<void> StaticMeshUvBox::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // 놓을 자리가 없으면 테두리만 남는다.
    if (GetGeometry().size.x <= 2.0f * Border) {
        return Result<void>::Success();
    }

    Result<void> drawn = list.TryAddBrush(
        GetGeometry(), ui::Brush::RoundedBox(UvBackground, 0.0f, UvBorder, Border), White, layer);
    if (drawn) {
        drawn = PaintEdges(list, layer, edges_.View(), false);
    }

    return drawn ? PaintEdges(list, layer, selected_.View(), true) : Move(drawn);
}

Result<void> StaticMeshUvBox::PaintEdges(ui::PaintList& list, int32 layer,
                                         Span<const StaticMeshUvEdge> edges,
                                         bool selected) const noexcept {
    // 변마다 선을 부르면 기록이 변의 수만큼 생긴다. 색마다 네모를 모아 넘긴다.
    struct Batch {
        LinearColor color{};
        Array<Vec2> vertices;
    };

    const LinearColor inside = selected ? Yellow : selected_.IsEmpty() ? White : UvUnselected;
    Batch batches[] = {{inside, Array<Vec2>(allocator_)},
                       {selected ? inside : UvOutside, Array<Vec2>(allocator_)}};
    const auto flush = [&](Batch& batch) noexcept {
        Result<void> drawn =
            batch.vertices.IsEmpty()
                ? Result<void>::Success()
                : list.TryAddTriangles(GetGeometry(), batch.vertices.View(), batch.color, layer);
        batch.vertices.Clear();
        return drawn;
    };
    const Vec2 origin{Border, Border};
    const float size = GetGeometry().size.x - 2.0f * Border;
    const float thickness = selected ? SelectedUvLineThickness : UvLineThickness;
    for (const StaticMeshUvEdge& edge : edges) {
        Batch& batch = batches[IsInside(edge.a) && IsInside(edge.b) ? 0 : 1];
        Vec2 vertices[EdgeVertices];
        if (!WriteEdge(origin + edge.a * size, origin + edge.b * size, thickness, vertices)) {
            continue;
        }

        if (auto added = batch.vertices.TryAppend(Span<const Vec2>(vertices)); !added) {
            return added;
        }

        if (batch.vertices.Size() == ChunkEdges * EdgeVertices) {
            if (auto drawn = flush(batch); !drawn) {
                return drawn;
            }
        }
    }

    auto drawn = flush(batches[0]);
    return drawn ? flush(batches[1]) : Move(drawn);
}

} // namespace rocks::editor
