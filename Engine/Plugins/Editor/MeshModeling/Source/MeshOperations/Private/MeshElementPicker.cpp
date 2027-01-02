#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshBrushSurface.h>
#include <MeshOperations/MeshElementPicker.h>

namespace rocks {

namespace mesh_element_picker_file {

// 자기에게 붙은 면이 자기를 가리지 않도록 눈까지 거리의 이만큼은 봐준다. 요소를 눈 쪽으로 당겨
// 그리는 거리(Docs/Design/MeshModeling 7.8절)와 같다.
constexpr double Clearance = 1.0e-3;
// 삼각형을 면 하나로 자르면 꼭짓점이 하나 늘 수 있다.
constexpr uint32 MaxCorners = 3 + MeshPickVolume::SideCount;
// 시선과 나란한가를 재는 1 − cos과 평면에서의 거리다(UE KINDA_SMALL_NUMBER).
constexpr double AlignTolerance = 1.0e-4;

// 광선에서 선분 a–b에 가장 가까운 선분 위의 자리다.
Vec3d NearestOnSegment(const MeshPickRay& ray, const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d along = b - a;
    // 광선에 수직인 쪽만 보면 점과 선분의 거리다.
    const Vec3d flatAlong = along - ray.direction * Dot(along, ray.direction);
    const Vec3d toOrigin = ray.origin - a;
    const Vec3d flatOrigin = toOrigin - ray.direction * Dot(toOrigin, ray.direction);
    const double square = Dot(flatAlong, flatAlong);
    const double t = square > 0.0 ? math::Clamp(Dot(flatOrigin, flatAlong) / square, 0.0, 1.0)
                     // 광선과 나란하면 눈에 가까운 끝이다.
                     : Dot(along, ray.direction) < 0.0 ? 1.0
                                                       : 0.0;
    return a + along * t;
}

bool IsHidden(const MeshBrushSurface& surface, const MeshPickRay& ray, const Vec3d& at) noexcept {
    // 직교면 눈이 한 점이 아니라 평면이다.
    const Vec3d eye =
        ray.slope > 0.0 ? ray.origin : at - ray.direction * Dot(at - ray.origin, ray.direction);
    const Vec3d toward = at - eye;
    const double distance = toward.Length();
    const Optional<MeshBrushHit> hit = surface.Trace(eye, toward, MeshFaceSide::Both);
    return hit.HasValue() && hit.Value().distance < distance * (1.0 - Clearance);
}

// from에서 to로 가는 쪽이 시선과 같은가다.
bool GoesAlong(const MeshPickRay& ray, const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d way = to - from;
    const double length = way.Length();
    return length > 0.0 && Dot(way, ray.direction) > length * (1.0 - AlignTolerance);
}

// 모서리와 시선이 만드는 평면이다. 모서리가 시선과 나란하면 법선이 0이다.
struct ViewPlane {
    ViewPlane(const MeshPickRay& ray, const Vec3d& a, const Vec3d& b) noexcept : point(a) {
        const Vec3d across = Cross(b - a, ray.direction);
        const double length = across.Length();
        normal = length > AlignTolerance * Distance(a, b) ? across * (1.0 / length) : Vec3d{};
    }

    bool IsValid() const noexcept {
        return Dot(normal, normal) > 0.0;
    }
    bool Holds(const Vec3d& at) const noexcept {
        return math::Abs(Dot(at - point, normal)) < AlignTolerance;
    }

    Vec3d point{};
    Vec3d normal{};
};

Result<void> AddOnce(Array<uint32>& out, uint32 id) noexcept {
    for (const uint32 known : out) {
        if (known == id) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(id);
}

// 볼록한 다각형을 면마다 자른다. 남은 것이 있으면 참이다.
bool Touches(const MeshPickVolume& volume, Vec3d (&corners)[MaxCorners], uint32 count) noexcept {
    for (const MeshPickVolume::Side& side : volume.sides) {
        Vec3d kept[MaxCorners];
        uint32 keptCount = 0;
        for (uint32 index = 0; index < count; ++index) {
            const Vec3d& from = corners[index];
            const Vec3d& to = corners[(index + 1) % count];
            const double fromDepth = Dot(side.normal, from) - side.offset;
            const double toDepth = Dot(side.normal, to) - side.offset;
            if (fromDepth >= 0.0 && keptCount < MaxCorners) {
                kept[keptCount++] = from;
            }

            if ((fromDepth >= 0.0) != (toDepth >= 0.0) && keptCount < MaxCorners) {
                kept[keptCount++] = from + (to - from) * (fromDepth / (fromDepth - toDepth));
            }
        }

        count = keptCount;
        for (uint32 index = 0; index < count; ++index) {
            corners[index] = kept[index];
        }

        if (count == 0) {
            return false;
        }
    }

    return true;
}

// 모서리도 두 점을 오가는 다각형으로 본다.
bool TouchesElement(const DynamicMesh& mesh, Span<const Vec3d> positions, MeshElementKind kind,
                    uint32 id, const MeshPickVolume& volume) noexcept {
    Vec3d corners[MaxCorners];
    uint32 count = 1;
    if (kind == MeshElementKind::Vertex) {
        corners[0] = positions[id];
    } else if (kind == MeshElementKind::Edge) {
        const MeshIndexPair ends = mesh.EdgeVertices(id);
        corners[0] = positions[ends[0]];
        corners[1] = positions[ends[1]];
        count = 2;
    } else {
        const MeshIndexTriple vertices = mesh.TriangleVertices(id);
        for (count = 0; count < 3; ++count) {
            corners[count] = positions[vertices[count]];
        }
    }

    return Touches(volume, corners, count);
}

} // namespace mesh_element_picker_file

using namespace mesh_element_picker_file;

MeshElementPicker::MeshElementPicker(Allocator& allocator) noexcept
    : triangles_(allocator), candidates_(allocator) {
}

Result<void> MeshElementPicker::Pick(const DynamicMesh& mesh, const MeshBrushSurface& surface,
                                     MeshElementKind kind, const MeshPickRay& ray,
                                     Array<uint32>& out) noexcept {
    out.Clear();
    const Span<const Vec3d> positions = surface.Positions();
    const bool isFlat = ray.slope == 0.0;
    // 옆으로 선 모서리는 정점으로, 옆으로 선 면은 모서리로 보인다. 그것부터 본다.
    if (isFlat && kind != MeshElementKind::Vertex) {
        const bool isEdge = kind == MeshElementKind::Edge;
        auto found = FindNearest(mesh, surface,
                                 isEdge ? MeshElementKind::Vertex : MeshElementKind::Edge, ray);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value().HasValue()) {
            const Candidate& nearest = found.Value().Value();
            auto added = isEdge ? AddEdgesAlongView(mesh, positions, ray, nearest, out)
                                : AddFacesAlongView(mesh, positions, ray, nearest, out);
            if (!added || !out.IsEmpty()) {
                return added;
            }
        }
    }

    if (kind == MeshElementKind::Triangle) {
        const Optional<MeshBrushHit> hit =
            surface.Trace(ray.origin, ray.direction, MeshFaceSide::Both);
        return hit.HasValue() ? out.TryPushBack(hit.Value().triangle) : Result<void>::Success();
    }

    auto found = FindNearest(mesh, surface, kind, ray);
    if (!found || !found.Value().HasValue()) {
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    }

    const Candidate& nearest = found.Value().Value();
    if (auto added = out.TryPushBack(nearest.id); !added || !isFlat) {
        return added;
    }

    return kind == MeshElementKind::Vertex ? AddAlignedVertices(ray, nearest, out)
                                           : AddAlignedEdges(mesh, positions, ray, nearest, out);
}

Result<Optional<MeshElementPicker::Candidate>>
MeshElementPicker::FindNearest(const DynamicMesh& mesh, const MeshBrushSurface& surface,
                               MeshElementKind kind, const MeshPickRay& ray) noexcept {
    using Found = Result<Optional<Candidate>>;
    triangles_.Clear();
    candidates_.Clear();
    if (auto collected = surface.CollectNearRay(ray, triangles_); !collected) {
        return Found::Failure(collected.Error());
    }

    const Span<const Vec3d> positions = surface.Positions();
    for (const uint32 triangle : triangles_) {
        const MeshIndexTriple vertices = mesh.TriangleVertices(triangle);
        const MeshIndexTriple edges = mesh.TriangleEdges(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const Vec3d& start = positions[vertices[corner]];
            const Vec3d at =
                kind == MeshElementKind::Vertex
                    ? start
                    : NearestOnSegment(ray, start, positions[vertices[(corner + 1) % 3]]);
            const double depth = Dot(at - ray.origin, ray.direction);
            const double aside = Distance(at, ray.origin + ray.direction * depth);
            if (!(depth > 0.0) || !(aside < ray.reach + ray.slope * depth)) {
                continue;
            }

            // 직교의 깊이는 눈에서의 거리가 아니므로 곱하지 않는다. 한 줄로 선 것은 같은 점수다.
            const double score =
                ray.slope > 0.0 ? aside * depth : math::Floor(aside / AlignTolerance + 0.5);
            const uint32 id = kind == MeshElementKind::Vertex ? vertices[corner] : edges[corner];
            if (auto added = candidates_.TryPushBack({id, score, depth, at}); !added) {
                return Found::Failure(added.Error());
            }
        }
    }

    algo::Sort(candidates_.View(), [](const Candidate& left, const Candidate& right) noexcept {
        if (left.score != right.score) {
            return left.score < right.score;
        }

        return left.depth != right.depth ? left.depth < right.depth : left.id < right.id;
    });
    uint32 last = InvalidMeshId;
    for (const Candidate& candidate : candidates_) {
        // 이웃한 삼각형이 같은 요소를 거듭 낸다.
        if (candidate.id != last && !IsHidden(surface, ray, candidate.at)) {
            return Found::Success(candidate);
        }

        last = candidate.id;
    }

    return Found::Success({});
}

Result<void> MeshElementPicker::AddAlignedVertices(const MeshPickRay& ray, const Candidate& nearest,
                                                   Array<uint32>& out) const noexcept {
    for (const Candidate& candidate : candidates_) {
        if (GoesAlong(ray, nearest.at, candidate.at)) {
            if (auto added = AddOnce(out, candidate.id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MeshElementPicker::AddAlignedEdges(const DynamicMesh& mesh,
                                                Span<const Vec3d> positions, const MeshPickRay& ray,
                                                const Candidate& nearest,
                                                Array<uint32>& out) const noexcept {
    const MeshIndexPair ends = mesh.EdgeVertices(nearest.id);
    const ViewPlane plane(ray, positions[ends[0]], positions[ends[1]]);
    if (!plane.IsValid()) {
        return Result<void>::Success();
    }

    for (const Candidate& candidate : candidates_) {
        const MeshIndexPair other = mesh.EdgeVertices(candidate.id);
        if (plane.Holds(positions[other[0]]) && plane.Holds(positions[other[1]])) {
            if (auto added = AddOnce(out, candidate.id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MeshElementPicker::AddEdgesAlongView(const DynamicMesh& mesh,
                                                  Span<const Vec3d> positions,
                                                  const MeshPickRay& ray, const Candidate& nearest,
                                                  Array<uint32>& out) const noexcept {
    const auto add = [&](uint32 vertex, bool onlyAway) noexcept {
        for (const uint32 edge : mesh.VertexEdges(vertex)) {
            const MeshIndexPair ends = mesh.EdgeVertices(edge);
            const Vec3d& from = positions[vertex];
            const Vec3d& to = positions[ends[0] == vertex ? ends[1] : ends[0]];
            if (GoesAlong(ray, from, to) || (!onlyAway && GoesAlong(ray, to, from))) {
                if (auto added = AddOnce(out, edge); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    // 맞은 정점에서 뒤로 가는 것이 없으면 옆으로 선 모서리를 가리킨 것이 아니다.
    auto added = add(nearest.id, true);
    if (!added || out.IsEmpty()) {
        return added;
    }

    for (const Candidate& candidate : candidates_) {
        if (added && GoesAlong(ray, nearest.at, candidate.at)) {
            added = add(candidate.id, false);
        }
    }

    return added;
}

Result<void> MeshElementPicker::AddFacesAlongView(const DynamicMesh& mesh,
                                                  Span<const Vec3d> positions,
                                                  const MeshPickRay& ray, const Candidate& nearest,
                                                  Array<uint32>& out) const noexcept {
    const MeshIndexPair ends = mesh.EdgeVertices(nearest.id);
    const Vec3d& start = positions[ends[0]];
    const Vec3d along = positions[ends[1]] - start;
    const ViewPlane plane(ray, start, positions[ends[1]]);
    if (!plane.IsValid()) {
        return Result<void>::Success();
    }

    const auto add = [&](uint32 edge, bool onlyAway) noexcept {
        const MeshIndexPair sides = mesh.EdgeTriangles(edge);
        for (uint32 side = 0; side < 2; ++side) {
            const uint32 triangle = sides[side];
            if (triangle == InvalidMeshId) {
                continue;
            }

            bool isFlat = true;
            bool goesAway = false;
            const MeshIndexTriple vertices = mesh.TriangleVertices(triangle);
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = vertices[corner];
                isFlat = isFlat && plane.Holds(positions[vertex]);
                goesAway = goesAway || Dot(Cross(along, positions[vertex] - start), plane.normal) >
                                           AlignTolerance * along.Length();
            }

            if (isFlat && (goesAway || !onlyAway)) {
                if (auto added = AddOnce(out, triangle); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    auto added = add(nearest.id, true);
    if (!added || out.IsEmpty()) {
        return added;
    }

    for (const Candidate& candidate : candidates_) {
        const MeshIndexPair other = mesh.EdgeVertices(candidate.id);
        if (added && plane.Holds(positions[other[0]]) && plane.Holds(positions[other[1]])) {
            added = add(candidate.id, false);
        }
    }

    return added;
}

Result<void> MeshElementPicker::PickInside(const DynamicMesh& mesh, const MeshBrushSurface& surface,
                                           MeshElementKind kind, const MeshPickVolume& volume,
                                           Array<uint32>& out) const noexcept {
    out.Clear();
    Result<void> made = Result<void>::Success();
    const auto add = [&](uint32 id) noexcept {
        if (made && TouchesElement(mesh, surface.Positions(), kind, id, volume)) {
            made = out.TryPushBack(id);
        }
    };
    if (kind == MeshElementKind::Vertex) {
        for (const uint32 vertex : mesh.Vertices()) {
            // 삼각형이 없는 정점은 보이지 않는다.
            if (mesh.VertexTriangleCount(vertex) > 0) {
                add(vertex);
            }
        }
    } else if (kind == MeshElementKind::Edge) {
        for (const uint32 edge : mesh.Edges()) {
            add(edge);
        }
    } else {
        for (const uint32 triangle : mesh.Triangles()) {
            add(triangle);
        }
    }

    return made;
}

} // namespace rocks
