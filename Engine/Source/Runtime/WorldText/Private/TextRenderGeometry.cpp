#include "TextRenderGeometry.h"

#include <Base/NumericLimits.h>

// Docs/Design/Font 18.5절.
namespace rocks::detail {

namespace {

constexpr usize QuadVertexCount = 4;
constexpr usize QuadIndexCount = 6;
// 정점 순서는 왼쪽 위, 오른쪽 위, 왼쪽 아래, 오른쪽 아래다. 앞면이 +X를 본다.
constexpr uint32 FrontQuadIndices[QuadIndexCount] = {0, 3, 1, 0, 2, 3};
// 한 축만 뒤집으면 면이 뒤를 보므로 거꾸로 돈다.
constexpr uint32 MirroredQuadIndices[QuadIndexCount] = {0, 1, 3, 0, 3, 2};

// 첫 줄의 위쪽을 올릴 높이다.
float VerticalOffset(const PrebakedTextLayout& layout,
                     TextRenderVerticalAlignment alignment) noexcept {
    switch (alignment) {
    case TextRenderVerticalAlignment::TextTop:
        return 0.0f;
    case TextRenderVerticalAlignment::TextCenter:
        return layout.size.y * 0.5f;
    case TextRenderVerticalAlignment::TextBottom:
        return layout.size.y;
    case TextRenderVerticalAlignment::QuadTop:
        return -layout.lineHeight;
    }

    return 0.0f;
}

// 정렬에 쓴 상자의 왼쪽 끝이다(읽는 방향의 좌표).
float LeftEdge(const PrebakedTextLayout& layout, PrebakedTextAlignment alignment) noexcept {
    switch (alignment) {
    case PrebakedTextAlignment::Left:
        return 0.0f;
    case PrebakedTextAlignment::Center:
        return layout.size.x * -0.5f;
    case PrebakedTextAlignment::Right:
        return -layout.size.x;
    }

    return 0.0f;
}

// 놓은 글의 좌표(오른쪽, 아래)를 컴포넌트의 지역 좌표로 옮긴다.
class PlaneMapping {
public:
    PlaneMapping(const PrebakedTextLayout& layout, const TextRenderPlacement& placement) noexcept
        : offset_(VerticalOffset(layout, placement.verticalAlignment)),
          horizontalSign_(placement.flipsHorizontally ? -1.0f : 1.0f),
          verticalSign_(placement.flipsVertically ? -1.0f : 1.0f) {
    }

    Vec3 Map(float right, float down) const noexcept {
        return Vec3(0.0f, -right * horizontalSign_, (offset_ - down) * verticalSign_);
    }

    float HorizontalSign() const noexcept {
        return horizontalSign_;
    }

    float BitangentSign() const noexcept {
        return horizontalSign_ * verticalSign_;
    }

private:
    float offset_;
    float horizontalSign_;
    float verticalSign_;
};

} // namespace

Result<void> CollectTextRenderRuns(Span<const PrebakedTextQuad> quads,
                                   Array<TextRenderRun>& out) noexcept {
    out.Clear();
    for (const PrebakedTextQuad& quad : quads) {
        if (out.IsEmpty() || out[out.Size() - 1].page != quad.page) {
            if (auto added = out.TryPushBack(TextRenderRun{quad.page, 0}); !added) {
                out.Clear();
                return added;
            }
        }

        ++out[out.Size() - 1].quadCount;
    }

    return Result<void>::Success();
}

Result<void> BuildTextRenderVertices(const PrebakedTextLayout& layout,
                                     const TextRenderPlacement& placement,
                                     Array<SceneMeshVertex>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(layout.quads.Size() * QuadVertexCount); !reserved) {
        return reserved;
    }

    const PlaneMapping mapping(layout, placement);
    SceneMeshVertex vertex;
    vertex.normal = Vec3(1.0f, 0.0f, 0.0f);
    vertex.tangent = Vec3(0.0f, -mapping.HorizontalSign(), 0.0f);
    vertex.bitangentSign = mapping.BitangentSign();
    vertex.color = placement.color;
    for (const PrebakedTextQuad& quad : layout.quads) {
        const Vec2 low = quad.position;
        const Vec2 high = quad.position + quad.size;
        for (usize corner = 0; corner < QuadVertexCount; ++corner) {
            const bool isRight = (corner & 1) != 0;
            const bool isLower = (corner & 2) != 0;
            vertex.position = mapping.Map(isRight ? high.x : low.x, isLower ? high.y : low.y);
            vertex.uv = Vec2(isRight ? quad.uv.max.x : quad.uv.min.x,
                             isLower ? quad.uv.max.y : quad.uv.min.y);
            // 자리는 위에서 잡았다.
            (void)out.TryPushBack(vertex);
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<SceneMesh>> BuildTextRenderMesh(const PrebakedTextLayout& layout,
                                                 Span<const TextRenderRun> runs,
                                                 const TextRenderPlacement& placement) noexcept {
    using MeshResult = Result<SharedPtr<SceneMesh>>;
    const usize quadCount = layout.quads.Size();
    if (quadCount == 0) {
        return MeshResult::Success(nullptr);
    }

    Allocator& allocator = layout.quads.GetAllocator();
    // 정점과 index의 번호가 32 bit를 넘지 않는지는 이것이 본다.
    if (SceneMesh::BufferSize(quadCount * QuadVertexCount, 1, quadCount * QuadIndexCount) >
        NumericLimits<uint32>::Max()) {
        return MeshResult::Failure(ErrorCode::CapacityExceeded);
    }

    Array<SceneMeshVertex> vertices(allocator);
    if (auto built = BuildTextRenderVertices(layout, placement, vertices); !built) {
        return MeshResult::Failure(built.Error());
    }

    Array<uint32> indices(allocator);
    if (auto reserved = indices.TryReserve(quadCount * QuadIndexCount); !reserved) {
        return MeshResult::Failure(reserved.Error());
    }

    const uint32(&pattern)[QuadIndexCount] =
        placement.IsMirrored() ? MirroredQuadIndices : FrontQuadIndices;
    for (usize quad = 0; quad < quadCount; ++quad) {
        for (const uint32 index : pattern) {
            (void)indices.TryPushBack(static_cast<uint32>(quad * QuadVertexCount) + index);
        }
    }

    Array<SceneMeshSection> sections(allocator);
    uint32 firstIndex = 0;
    for (const TextRenderRun& run : runs) {
        const SceneMeshSection section{firstIndex, run.quadCount * 2};
        if (auto added = sections.TryPushBack(section); !added) {
            return MeshResult::Failure(added.Error());
        }

        firstIndex += run.quadCount * static_cast<uint32>(QuadIndexCount);
    }

    SceneMeshDesc desc;
    desc.vertices = vertices.View();
    desc.indices = indices.View();
    desc.sections = sections.View();
    return SceneMesh::TryCreate(desc);
}

Box<double> TextRenderBounds(const PrebakedTextLayout& layout, PrebakedTextAlignment alignment,
                             const TextRenderPlacement& placement) noexcept {
    Box<double> bounds = Box<double>::Empty();
    if (layout.lineCount == 0) {
        return bounds;
    }

    const PlaneMapping mapping(layout, placement);
    const auto include = [&](Vec2 low, Vec2 high) noexcept {
        bounds = bounds.ExpandedToInclude(Vec3d(mapping.Map(low.x, low.y)))
                     .ExpandedToInclude(Vec3d(mapping.Map(high.x, high.y)));
    };
    const Vec2 corner(LeftEdge(layout, alignment), 0.0f);
    include(corner, corner + layout.size);
    for (const PrebakedTextQuad& quad : layout.quads) {
        include(quad.position, quad.position + quad.size);
    }

    return bounds;
}

} // namespace rocks::detail
