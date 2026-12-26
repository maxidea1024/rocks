// 구간 자르기다(Docs/Design/DynamicMesh 3.4절).
#include "MeshInputChecks.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ProceduralMesh/SectionSlice.h>

namespace rocks {
namespace {

// 삼각형을 평면 하나로 나눈 한쪽의 가장 많은 정점 수다.
constexpr usize MaximumPieceCorners = 4;

float MixValue(float from, float to, double ratio) noexcept {
    return static_cast<float>(static_cast<double>(from) +
                              (static_cast<double>(to) - static_cast<double>(from)) * ratio);
}

Vec2 MixValue(const Vec2& from, const Vec2& to, double ratio) noexcept {
    return Vec2(MixValue(from.x, to.x, ratio), MixValue(from.y, to.y, ratio));
}

Vec3 MixValue(const Vec3& from, const Vec3& to, double ratio) noexcept {
    return Vec3(MixValue(from.x, to.x, ratio), MixValue(from.y, to.y, ratio),
                MixValue(from.z, to.z, ratio));
}

// UE처럼 버림한다.
uint8 MixChannel(uint8 from, uint8 to, double ratio) noexcept {
    return static_cast<uint8>(static_cast<double>(from) +
                              (static_cast<double>(to) - static_cast<double>(from)) * ratio);
}

// kept에서 removed 쪽으로 ratio만큼 간 정점이다. 길이를 정할 수 없는 방향은 kept의 값이다.
ProceduralMeshVertex MixVertex(const ProceduralMeshVertex& kept,
                               const ProceduralMeshVertex& removed, double ratio) noexcept {
    ProceduralMeshVertex mixed;
    mixed.position = MixValue(kept.position, removed.position, ratio);
    mixed.normal = MixValue(kept.normal, removed.normal, ratio).NormalizedOr(kept.normal);
    mixed.tangent.direction = MixValue(kept.tangent.direction, removed.tangent.direction, ratio)
                                  .NormalizedOr(kept.tangent.direction);
    mixed.tangent.flipBitangent = kept.tangent.flipBitangent;
    mixed.color = Color(MixChannel(kept.color.r, removed.color.r, ratio),
                        MixChannel(kept.color.g, removed.color.g, ratio),
                        MixChannel(kept.color.b, removed.color.b, ratio),
                        MixChannel(kept.color.a, removed.color.a, ratio));
    mixed.uv0 = MixValue(kept.uv0, removed.uv0, ratio);
    mixed.uv1 = MixValue(kept.uv1, removed.uv1, ratio);
    mixed.uv2 = MixValue(kept.uv2, removed.uv2, ratio);
    mixed.uv3 = MixValue(kept.uv3, removed.uv3, ratio);
    return mixed;
}

// 한쪽 조각의 정점과 삼각형을 모은다.
class SlicePiece {
public:
    SlicePiece(Allocator& vertexAllocator, Allocator& indexAllocator) noexcept
        : vertices_(vertexAllocator), indices_(indexAllocator) {
    }

    Result<uint32> AddVertex(const ProceduralMeshVertex& vertex) noexcept {
        if (vertices_.Size() >= NumericLimits<uint32>::Max()) {
            return Result<uint32>::Failure(ErrorCode::Overflow);
        }

        const auto index = static_cast<uint32>(vertices_.Size());
        if (auto pushed = vertices_.TryPushBack(vertex); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
        return Result<uint32>::Success(index);
    }

    // 볼록 다각형을 첫 정점에서 부채꼴로 나눈다.
    Result<void> AddPolygon(Span<const uint32> polygon) noexcept {
        for (usize corner = 2; corner < polygon.Size(); ++corner) {
            const uint32 triangle[] = {polygon[0], polygon[corner - 1], polygon[corner]};
            if (auto appended = indices_.TryAppend(Span<const uint32>(triangle)); !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    void MoveTo(ProceduralMeshSection& section) noexcept {
        section.vertices = Move(vertices_);
        section.indices = Move(indices_);
    }

    const ProceduralMeshVertex& Vertex(uint32 index) const noexcept {
        return vertices_[index];
    }

private:
    Array<ProceduralMeshVertex> vertices_;
    Array<uint32> indices_;
};

// 다각형의 정점 번호다. 삼각형을 한 번 자르면 넷을 넘지 않는다.
struct PieceCorners {
    void Add(uint32 index) noexcept {
        values[count] = index;
        ++count;
    }

    Span<const uint32> View() const noexcept {
        return Span<const uint32>(values, count);
    }

    uint32 values[MaximumPieceCorners] = {};
    usize count = 0;
};

class SectionSlicer {
public:
    SectionSlicer(const ProceduralMeshSection& source, SlicePiece& kept, SlicePiece* other,
                  Allocator& allocator) noexcept
        : source_(source), kept_(kept), other_(other), distances_(allocator),
          pieceIndex_(allocator), cuts_(allocator) {
    }

    Result<void> Run(const Plane<double>& plane, Array<SectionSliceEdge>& edges) noexcept {
        if (auto placed = PlaceVertices(plane); !placed) {
            return placed;
        }

        const Span<const uint32> indices = source_.indices.View();
        for (usize first = 0; first < indices.Size(); first += 3) {
            if (auto sliced = SliceTriangle(indices.Slice(first, 3), edges); !sliced) {
                return sliced;
            }
        }

        return Result<void>::Success();
    }

private:
    // 자른 모서리에 생긴 정점의 두 조각 안 번호다.
    struct CutVertex {
        uint32 kept = 0;
        uint32 other = 0;
    };

    bool IsKept(uint32 vertex) const noexcept {
        return distances_[vertex] > 0.0;
    }

    Result<void> PlaceVertices(const Plane<double>& plane) noexcept {
        const usize count = source_.vertices.Size();
        if (auto resized = distances_.TryResize(count); !resized) {
            return resized;
        }
        if (auto resized = pieceIndex_.TryResize(count); !resized) {
            return resized;
        }

        for (usize vertex = 0; vertex < count; ++vertex) {
            const ProceduralMeshVertex& value = source_.vertices[vertex];
            distances_[vertex] = plane.SignedDistance(Vec3d(value.position));
            SlicePiece* piece = distances_[vertex] > 0.0 ? &kept_ : other_;
            if (piece == nullptr) {
                continue;
            }

            auto added = piece->AddVertex(value);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
            pieceIndex_[vertex] = added.Value();
        }

        return Result<void>::Success();
    }

    Result<void> SliceTriangle(Span<const uint32> triangle,
                               Array<SectionSliceEdge>& edges) noexcept {
        PieceCorners keptCorners;
        PieceCorners otherCorners;
        SectionSliceEdge edge;
        bool crosses = false;
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 vertex = triangle[corner];
            const uint32 next = triangle[(corner + 1) % 3];
            (IsKept(vertex) ? keptCorners : otherCorners).Add(pieceIndex_[vertex]);
            if (IsKept(vertex) == IsKept(next)) {
                continue;
            }

            auto cut = IsKept(vertex) ? CutEdge(vertex, next) : CutEdge(next, vertex);
            if (!cut) {
                return Result<void>::Failure(cut.Error());
            }

            keptCorners.Add(cut.Value().kept);
            otherCorners.Add(cut.Value().other);
            // 남는 쪽을 벗어나는 점이 시작이다. 그래서 이웃한 삼각형의 선이 같은 쪽으로 이어진다.
            (IsKept(vertex) ? edge.start : edge.end) = kept_.Vertex(cut.Value().kept).position;
            crosses = true;
        }

        if (auto added = kept_.AddPolygon(keptCorners.View()); !added) {
            return added;
        }
        if (other_ != nullptr) {
            if (auto added = other_->AddPolygon(otherCorners.View()); !added) {
                return added;
            }
        }

        if (!crosses || edge.start == edge.end) {
            return Result<void>::Success();
        }
        return edges.TryPushBack(edge);
    }

    // 모서리가 평면과 만나는 정점이다. 같은 모서리는 한 번만 만든다.
    Result<CutVertex> CutEdge(uint32 kept, uint32 removed) noexcept {
        const uint64 key = (static_cast<uint64>(kept) << 32) | removed;
        if (const CutVertex* known = cuts_.Find(key)) {
            return Result<CutVertex>::Success(*known);
        }

        // 남는 쪽은 0보다 크고 빠지는 쪽은 0 이하라 분모는 늘 양수다.
        const double ratio =
            math::Clamp(distances_[kept] / (distances_[kept] - distances_[removed]), 0.0, 1.0);
        const ProceduralMeshVertex mixed =
            MixVertex(source_.vertices[kept], source_.vertices[removed], ratio);

        CutVertex cut;
        auto keptIndex = kept_.AddVertex(mixed);
        if (!keptIndex) {
            return Result<CutVertex>::Failure(keptIndex.Error());
        }

        cut.kept = keptIndex.Value();
        if (other_ != nullptr) {
            auto otherIndex = other_->AddVertex(mixed);
            if (!otherIndex) {
                return Result<CutVertex>::Failure(otherIndex.Error());
            }
            cut.other = otherIndex.Value();
        }

        if (auto inserted = cuts_.Insert(uint64{key}, CutVertex{cut}); !inserted) {
            return Result<CutVertex>::Failure(inserted.Error());
        }
        return Result<CutVertex>::Success(cut);
    }

    const ProceduralMeshSection& source_;
    SlicePiece& kept_;
    SlicePiece* other_;
    Array<double> distances_;
    // 정점마다 자기 조각 안의 번호다. 버리는 쪽의 정점은 0이다(쓰지 않는다).
    Array<uint32> pieceIndex_;
    HashMap<uint64, CutVertex> cuts_;
};

bool IsSliceSourceValid(const ProceduralMeshSection& source) noexcept {
    for (const ProceduralMeshVertex& vertex : source.vertices) {
        if (!vertex.position.IsFinite()) {
            return false;
        }
    }

    return detail::AreTriangleIndices(source.indices.View(), source.vertices.Size());
}

} // namespace

Result<void> SliceSection(const ProceduralMeshSection& source, const Plane<double>& plane,
                          ProceduralMeshSection& kept, ProceduralMeshSection* other,
                          Array<SectionSliceEdge>& edges) noexcept {
    if (!plane.IsValid() || other == &kept || !IsSliceSourceValid(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProceduralMeshSection& otherStorage = other != nullptr ? *other : kept;
    SlicePiece keptPiece(kept.vertices.GetAllocator(), kept.indices.GetAllocator());
    SlicePiece otherPiece(otherStorage.vertices.GetAllocator(),
                          otherStorage.indices.GetAllocator());
    Array<SectionSliceEdge> newEdges(edges.GetAllocator());

    SectionSlicer slicer(source, keptPiece, other != nullptr ? &otherPiece : nullptr,
                         kept.vertices.GetAllocator());
    if (auto sliced = slicer.Run(plane, newEdges); !sliced) {
        return sliced;
    }
    if (auto appended = edges.TryAppend(newEdges.View()); !appended) {
        return appended;
    }

    // source가 kept나 other일 수 있으므로 마지막에 한꺼번에 옮긴다.
    const bool collisionEnabled = source.collisionEnabled;
    const bool visible = source.visible;
    keptPiece.MoveTo(kept);
    kept.collisionEnabled = collisionEnabled;
    kept.visible = visible;
    if (other != nullptr) {
        otherPiece.MoveTo(*other);
        other->collisionEnabled = collisionEnabled;
        other->visible = visible;
    }

    return Result<void>::Success();
}

} // namespace rocks
