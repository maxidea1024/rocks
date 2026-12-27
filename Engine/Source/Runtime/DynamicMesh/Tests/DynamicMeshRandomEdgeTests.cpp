// 모서리 연산을 섞어 하며 정답 구현과 맞대는 시험이다(Docs/Design/DynamicMesh 5.8절). 정답은 접기와
// 합치기를 정점 이름 바꾸기로 하고, 그 결과가 메시 규칙을 지키는지로 받아들일지 정한다.
#include "DynamicMeshModel.h"
#include "DynamicMeshTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_random_edge_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr uint32 Steps = 1000;
// 삼각형 수를 이 사이에 두도록 늘리는 연산과 줄이는 연산을 고른다.
constexpr uint32 FewTriangles = 12;
constexpr uint32 ManyTriangles = 36;
constexpr uint32 AroundEvery = 10;

enum class StartShape : uint8 {
    Grid,
    Octahedron,
    Tetrahedron
};

class RandomEdgeEditor {
public:
    RandomEdgeEditor(uint64 seed, StartShape shape, Allocator& allocator) noexcept
        : random_(seed), shape_(shape), mesh_(allocator), model_(allocator), materials_(allocator) {
        MeshAttributes& attributes = mesh_.Attributes();
        REQUIRE(attributes.SetUvLayerCount(1) && attributes.EnableNormals());
        REQUIRE(attributes.EnableMaterialIds() && attributes.SetWeightLayerCount(1));
        Restart();
    }

    void Run() noexcept {
        for (uint32 step = 1; step <= Steps; ++step) {
            if (mesh_.TriangleCount() < 2) {
                Restart();
            }

            const uint64 version = mesh_.TopologyVersion();
            const uint32 accepted = accepted_;
            Edit();
            CHECK((mesh_.TopologyVersion() != version) == (accepted_ != accepted));
            const bool matched = model_.Matches(mesh_) && LayersMatch() &&
                                 (step % AroundEvery != 0 || model_.MatchesAround(mesh_));
            CHECK(matched);
            if (!matched || !IsSound(mesh_)) {
                return;
            }
        }

        for (const uint32 count : succeeded_) {
            CHECK(count != 0);
        }
    }

private:
    enum Operation : uint8 {
        Split,
        Flip,
        Poke,
        Collapse,
        MergeEdge,
        MergeVertex,
        SplitVertex,
        OperationCount
    };

    void Restart() noexcept {
        mesh_.Clear();
        if (shape_ == StartShape::Grid) {
            BuildGrid(mesh_, 3, 3);
        } else if (shape_ == StartShape::Octahedron) {
            BuildOctahedron(mesh_);
        } else {
            BuildTetrahedron(mesh_);
        }

        REQUIRE(model_.Read(mesh_));
        FillLayers();
    }

    // UV에는 이음매를 아무 데나 두고, 법선은 일부 삼각형에만 준다.
    void FillLayers() noexcept {
        MeshAttributes& attributes = mesh_.Attributes();
        const uint64 salt = random_.NextUInt32Below(1000);
        REQUIRE(attributes.UvLayer(0)->CreateFromPredicate(
            [salt](uint32 vertex, uint32 first, uint32 second) noexcept {
                return (vertex * 7 + (first + second) * 3 + salt) % 5 != 0;
            }));
        REQUIRE(attributes.Normals()->CreatePerVertex());
        // 원소마다 다른 값을 주어 이음매의 두 쪽을 구분한다.
        for (const uint32 element : attributes.UvLayer(0)->Elements()) {
            const Vec2 value(static_cast<float>(element), static_cast<float>(salt + element * 3));
            REQUIRE(attributes.UvLayer(0)->SetValue(element, value) == MeshEditStatus::Ok);
        }

        materials_.Clear();
        REQUIRE(materials_.TryResize(mesh_.TriangleIdLimit()));
        for (const uint32 triangle : mesh_.Triangles()) {
            materials_[triangle] = triangle + 1;
            REQUIRE(attributes.MaterialIds()->Set(triangle, triangle + 1) == MeshEditStatus::Ok);
            if (triangle % 4 == 0) {
                REQUIRE(attributes.Normals()->UnsetTriangle(triangle) == MeshEditStatus::Ok);
            }

            if (triangle % 5 == 2) {
                REQUIRE(attributes.UvLayer(0)->UnsetTriangle(triangle) == MeshEditStatus::Ok);
            }
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            const float weight = WeightAt(mesh_.Position(vertex));
            REQUIRE(attributes.WeightLayer(0)->Set(vertex, weight) == MeshEditStatus::Ok);
        }
    }

    // 위치에서 정한 가중치다. 모든 연산이 위치와 같은 비율로 섞으므로 언제나 맞아야 한다.
    static float WeightAt(const Vec3d& position) noexcept {
        return static_cast<float>(position.x * 2.0 - position.y + position.z * 0.5);
    }

    bool LayersMatch() const noexcept {
        const MeshAttributes& attributes = mesh_.Attributes();
        for (const uint32 vertex : mesh_.Vertices()) {
            const float expected = WeightAt(mesh_.Position(vertex));
            if (math::Abs(attributes.WeightLayer(0)->Get(vertex) - expected) > 1.0e-4f) {
                return false;
            }
        }

        for (const uint32 triangle : mesh_.Triangles()) {
            if (attributes.MaterialIds()->Get(triangle) != materials_[triangle]) {
                return false;
            }
        }

        return true;
    }

    void InheritMaterial(uint32 triangle, uint32 from) noexcept {
        if (triangle >= materials_.Size()) {
            REQUIRE(materials_.TryResize(usize{triangle} + 1));
        }

        materials_[triangle] = materials_[from];
    }

    // 모서리의 두 끝 가운데 두 삼각형이 다른 원소를 쓰는 끝의 수다. 한쪽에만 값이 있으면 3이다.
    uint32 CountSplitEnds(const MeshOverlayBase& overlay, uint32 edge) const noexcept {
        const MeshIndexPair ends = mesh_.EdgeVertices(edge);
        const MeshIndexPair sides = mesh_.EdgeTriangles(edge);
        if (sides[1] == InvalidMeshId) {
            return 0;
        }

        const MeshIndexTriple first = overlay.TriangleElements(sides[0]);
        const MeshIndexTriple second = overlay.TriangleElements(sides[1]);
        if ((first[0] == InvalidMeshId) != (second[0] == InvalidMeshId)) {
            return 3;
        }

        uint32 split = 0;
        for (const uint32 end : ends.ids) {
            split += first[model_.Triangle(sides[0]).IndexOf(end)] !=
                             second[model_.Triangle(sides[1]).IndexOf(end)]
                         ? 1
                         : 0;
        }

        return split;
    }

    bool AllowsFlip(uint32 edge) const noexcept {
        return CountSplitEnds(*mesh_.Attributes().UvLayer(0), edge) == 0 &&
               CountSplitEnds(*mesh_.Attributes().Normals(), edge) == 0;
    }

    bool AllowsCollapse(uint32 edge) const noexcept {
        return CountSplitEnds(*mesh_.Attributes().UvLayer(0), edge) != 1 &&
               CountSplitEnds(*mesh_.Attributes().Normals(), edge) != 1;
    }

    void Edit() noexcept {
        const uint32 draw = random_.NextUInt32Below(16);
        const bool few = mesh_.TriangleCount() < FewTriangles;
        const bool many = mesh_.TriangleCount() > ManyTriangles;
        if (few ? draw < 8 : !many && draw < 3) {
            random_.NextBool() ? SplitEdge() : PokeTriangle();
        } else if (many ? draw < 9 : draw < 6) {
            CollapseEdge();
        } else if (draw < 9) {
            FlipEdge();
        } else if (draw < 12) {
            MergeEdges();
        } else if (draw < 13) {
            MergeVertices();
        } else if (draw < 14) {
            SplitOneVertex();
        } else {
            BreakSomething();
        }
    }

    // 모서리 연산만으로는 드문 모양을 만든다: 구멍, 돌아간 삼각형, 홀로 있는 정점.
    void BreakSomething() noexcept {
        const uint32 triangle = AnyTriangle();
        const MeshIndexTriple corners = model_.Triangle(triangle);
        ++accepted_;
        if (random_.NextBool()) {
            REQUIRE(mesh_.ReverseTriangle(triangle) == MeshEditStatus::Ok);
            model_.SetTriangle(triangle, {{corners[1], corners[0], corners[2]}});
            return;
        }

        REQUIRE(mesh_.RemoveTriangle(triangle, IsolatedVertices::Keep) == MeshEditStatus::Ok);
        model_.SetTriangle(triangle, MeshIndexTriple{});
    }

    uint32 AnyTriangle() noexcept {
        uint32 triangle = InvalidMeshId;
        while (!mesh_.IsTriangle(triangle)) {
            triangle = random_.NextUInt32Below(mesh_.TriangleIdLimit());
        }

        return triangle;
    }

    // 있는 모서리 하나다. boundaryOnly면 경계에서 고르고, 없으면 InvalidMeshId다.
    uint32 AnyEdge(bool boundaryOnly) noexcept {
        Array<uint32> edges(mesh_.GetAllocator());
        for (const uint32 edge : mesh_.Edges()) {
            if (!boundaryOnly || mesh_.IsBoundaryEdge(edge)) {
                CHECK(edges.TryPushBack(edge));
            }
        }

        return edges.IsEmpty() ? InvalidMeshId
                               : edges[random_.NextUInt32Below(static_cast<uint32>(edges.Size()))];
    }

    uint32 AnyVertex() noexcept {
        uint32 vertex = InvalidMeshId;
        while (!mesh_.IsVertex(vertex)) {
            vertex = random_.NextUInt32Below(mesh_.VertexIdLimit());
        }

        return vertex;
    }

    bool Count(Operation operation, MeshEditStatus status, MeshEditStatus expected) noexcept {
        CHECK(status == expected);
        if (status != MeshEditStatus::Ok) {
            return false;
        }

        ++accepted_;
        ++succeeded_[operation];
        return true;
    }

    // 두 정점을 함께 쓰는 삼각형이다. 없는 자리는 InvalidMeshId다.
    MeshIndexPair Sides(uint32 a, uint32 b) const noexcept {
        MeshIndexPair sides;
        uint32 count = 0;
        for (uint32 triangle = 0; triangle < model_.TriangleLimit(); ++triangle) {
            if (model_.IsTriangle(triangle) && model_.Triangle(triangle).Contains(a) &&
                model_.Triangle(triangle).Contains(b)) {
                CHECK(count < 2);
                sides[count++] = triangle;
            }
        }

        return sides;
    }

    uint32 Opposing(uint32 triangle, uint32 a, uint32 b) const noexcept {
        for (const uint32 corner : model_.Triangle(triangle).ids) {
            if (corner != a && corner != b) {
                return corner;
            }
        }

        return InvalidMeshId;
    }

    static MeshIndexTriple Renamed(MeshIndexTriple corners, uint32 from, uint32 to) noexcept {
        for (uint32& corner : corners.ids) {
            corner = corner == from ? to : corner;
        }

        return corners;
    }

    // 정답의 사본에서 정점 이름을 바꾼 결과다. 정점이 겹친 삼각형은 지우고 그 수를 센다.
    struct Renaming {
        explicit Renaming(Allocator& allocator) noexcept : model(allocator) {
        }

        DynamicMeshModel model;
        uint32 degenerate = 0;
    };

    void Rename(Renaming& renaming, uint32 from, uint32 to) const noexcept {
        for (uint32 triangle = 0; triangle < renaming.model.TriangleLimit(); ++triangle) {
            if (!renaming.model.IsTriangle(triangle)) {
                continue;
            }

            const MeshIndexTriple before = renaming.model.Triangle(triangle);
            const bool both = before.Contains(from) && before.Contains(to);
            renaming.degenerate += both ? 1 : 0;
            renaming.model.SetTriangle(triangle,
                                       both ? MeshIndexTriple{} : Renamed(before, from, to));
        }

        renaming.model.SetVertex(from, false);
    }

    static bool IsManifold(const DynamicMeshModel& model) noexcept {
        for (uint32 triangle = 0; triangle < model.TriangleLimit(); ++triangle) {
            for (uint32 side = 0; model.IsTriangle(triangle) && side < 3; ++side) {
                const MeshIndexTriple& corners = model.Triangle(triangle);
                if (model.CountEdgeUses(corners[side], corners[(side + 1) % 3], InvalidMeshId) >
                    2) {
                    return false;
                }
            }
        }

        return true;
    }

    static bool SameCorners(const MeshIndexTriple& a, const MeshIndexTriple& b) noexcept {
        return a.Contains(b[0]) && a.Contains(b[1]) && a.Contains(b[2]);
    }

    // 이름을 바꾸어 새로 포개진 두 삼각형이 있는지다.
    bool Folds(const DynamicMeshModel& after) const noexcept {
        for (uint32 first = 0; first < after.TriangleLimit(); ++first) {
            for (uint32 second = first + 1; second < after.TriangleLimit(); ++second) {
                if (after.IsTriangle(first) && after.IsTriangle(second) &&
                    SameCorners(after.Triangle(first), after.Triangle(second)) &&
                    !SameCorners(model_.Triangle(first), model_.Triangle(second))) {
                    return true;
                }
            }
        }

        return false;
    }

    // from에서 to로 도는 삼각형 수다.
    uint32 CountDirected(uint32 from, uint32 to) const noexcept {
        uint32 count = 0;
        for (uint32 triangle = 0; triangle < model_.TriangleLimit(); ++triangle) {
            for (uint32 side = 0; model_.IsTriangle(triangle) && side < 3; ++side) {
                const MeshIndexTriple& corners = model_.Triangle(triangle);
                count += corners[side] == from && corners[(side + 1) % 3] == to ? 1 : 0;
            }
        }

        return count;
    }

    // a와 b를 합치면 정점 other로 가는 두 모서리가 붙는지다.
    bool Shares(uint32 a, uint32 b, uint32 other) const noexcept {
        return other != a && other != b && model_.CountEdgeUses(other, a, InvalidMeshId) != 0 &&
               model_.CountEdgeUses(other, b, InvalidMeshId) != 0;
    }

    // a와 b를 합칠 때 함께 붙는 두 경계 모서리가 같은 방향으로 도는 곳이 있는지다. 같은 정점이면
    // 붙을 것이 없다.
    bool Turns(uint32 a, uint32 b, const MeshIndexPair& except) const noexcept {
        for (uint32 other = 0; other < model_.VertexLimit(); ++other) {
            if (a != b && !except.Contains(other) && Shares(a, b, other) &&
                CountDirected(a, other) + CountDirected(b, other) != 1) {
                return true;
            }
        }

        return false;
    }

    bool IsBoundary(uint32 a, uint32 b) const noexcept {
        return model_.CountEdgeUses(a, b, InvalidMeshId) == 1;
    }

    bool TouchesBoundary(uint32 vertex) const noexcept {
        for (uint32 other = 0; other < model_.VertexLimit(); ++other) {
            if (other != vertex && IsBoundary(vertex, other)) {
                return true;
            }
        }

        return false;
    }

    void SplitEdge() noexcept {
        const uint32 edge = AnyEdge(false);
        const MeshIndexPair ends = mesh_.EdgeVertices(edge);
        const MeshIndexPair sides = Sides(ends[0], ends[1]);
        const uint32 sideCount = sides[1] == InvalidMeshId ? 1 : 2;
        const bool folded = sideCount == 2 && Opposing(sides[0], ends[0], ends[1]) ==
                                                  Opposing(sides[1], ends[0], ends[1]);
        const double t = random_.NextDouble01();
        const Vec3d position = Lerp(mesh_.Position(ends[0]), mesh_.Position(ends[1]), t);
        MeshEdgeSplit split;
        if (!Count(Split, mesh_.SplitEdge(edge, t, split),
                   folded ? MeshEditStatus::InvalidNeighborhood : MeshEditStatus::Ok)) {
            return;
        }

        CHECK(!model_.IsVertex(split.newVertex) && mesh_.Position(split.newVertex) == position);
        CHECK(split.edge == edge && split.vertices == ends && split.t == t);
        CHECK(mesh_.FindEdge(ends[0], split.newVertex) == edge);
        CHECK(mesh_.FindEdge(split.newVertex, ends[1]) == split.newEdge);
        model_.SetVertex(split.newVertex, true);
        for (uint32 side = 0; side < sideCount; ++side) {
            const uint32 triangle = split.triangles[side];
            CHECK(sides.Contains(triangle) && !model_.IsTriangle(split.newTriangles[side]));
            const MeshIndexTriple before = model_.Triangle(triangle);
            const uint32 opposing = Opposing(triangle, ends[0], ends[1]);
            CHECK(split.opposingVertices[side] == opposing);
            CHECK(split.newSpokes[side] == mesh_.FindEdge(split.newVertex, opposing));
            model_.SetTriangle(triangle, Renamed(before, ends[1], split.newVertex));
            model_.SetTriangle(split.newTriangles[side], Renamed(before, ends[0], split.newVertex));
            InheritMaterial(split.newTriangles[side], triangle);
        }
    }

    void FlipEdge() noexcept {
        const uint32 edge = AnyEdge(false);
        const MeshIndexPair ends = mesh_.EdgeVertices(edge);
        const MeshIndexPair sides = mesh_.EdgeTriangles(edge);
        MeshEditStatus expected = MeshEditStatus::Ok;
        MeshIndexTriple first;
        MeshIndexTriple second;
        if (sides[1] == InvalidMeshId) {
            expected = MeshEditStatus::IsBoundaryEdge;
        } else {
            const uint32 c = Opposing(sides[0], ends[0], ends[1]);
            const uint32 d = Opposing(sides[1], ends[0], ends[1]);
            const MeshIndexTriple before = model_.Triangle(sides[0]);
            const MeshIndexTriple other = model_.Triangle(sides[1]);
            const uint32 b = before[(before.IndexOf(c) + 2) % 3];
            const uint32 a = before[(before.IndexOf(c) + 1) % 3];
            expected = c == d ? MeshEditStatus::InvalidNeighborhood
                       : other[(other.IndexOf(d) + 1) % 3] != b
                           ? MeshEditStatus::OrientationMismatch
                       : model_.CountEdgeUses(c, d, InvalidMeshId) != 0 ? MeshEditStatus::EdgeExists
                       : AllowsFlip(edge)                               ? MeshEditStatus::Ok
                                          : MeshEditStatus::AttributeSeam;
            first = {{c, d, b}};
            second = {{d, c, a}};
        }

        MeshEdgeFlip flip;
        if (Count(Flip, mesh_.FlipEdge(edge, flip), expected)) {
            CHECK(flip.edge == edge && flip.triangles == sides);
            CHECK(flip.oldVertices.Contains(ends[0]) && flip.oldVertices.Contains(ends[1]));
            CHECK((flip.newVertices == MeshIndexPair{{first[0], first[1]}}));
            model_.SetTriangle(sides[0], first);
            model_.SetTriangle(sides[1], second);
        }
    }

    void PokeTriangle() noexcept {
        const uint32 triangle = AnyTriangle();
        const MeshIndexTriple corners = model_.Triangle(triangle);
        MeshTrianglePoke poke;
        if (!Count(Poke, mesh_.PokeTriangle(triangle, Vec3d(0.5, 0.25, 0.25), poke),
                   MeshEditStatus::Ok)) {
            return;
        }

        const uint32 center = poke.newVertex;
        CHECK(poke.triangle == triangle && poke.vertices == corners);
        for (uint32 corner = 0; corner < 3; ++corner) {
            CHECK(poke.newEdges[corner] == mesh_.FindEdge(corners[corner], center));
        }

        CHECK(!model_.IsVertex(center));
        model_.SetVertex(center, true);
        InheritMaterial(poke.newTriangles[0], triangle);
        InheritMaterial(poke.newTriangles[1], triangle);
        model_.SetTriangle(triangle, {{corners[0], corners[1], center}});
        model_.SetTriangle(poke.newTriangles[0], {{corners[1], corners[2], center}});
        model_.SetTriangle(poke.newTriangles[1], {{corners[2], corners[0], center}});
    }

    // 접을 수 있는지를 처음부터 센다. renaming은 접은 결과다.
    MeshEditStatus ExpectCollapse(uint32 keep, uint32 remove, const MeshCollapseOptions& options,
                                  const Renaming& renaming) const noexcept {
        const MeshIndexPair sides = Sides(keep, remove);
        if (sides[0] == InvalidMeshId) {
            return MeshEditStatus::NotAnEdge;
        }

        const bool inner = sides[1] != InvalidMeshId;
        const uint32 c = Opposing(sides[0], keep, remove);
        const uint32 d = inner ? Opposing(sides[1], keep, remove) : InvalidMeshId;
        if (c == d) {
            return MeshEditStatus::CollapsesComponent;
        }

        if (!IsManifold(renaming.model)) {
            return MeshEditStatus::InvalidNeighborhood;
        }

        bool shares = false;
        for (uint32 other = 0; other < model_.VertexLimit(); ++other) {
            shares = shares || (other != c && other != d && Shares(keep, remove, other));
        }

        if (shares && !options.allowHoleCollapse) {
            return MeshEditStatus::InvalidNeighborhood;
        }

        if (Turns(keep, remove, {{c, d}})) {
            return MeshEditStatus::OrientationMismatch;
        }

        if (!options.allowTetrahedronCollapse && Folds(renaming.model)) {
            return MeshEditStatus::CollapsesComponent;
        }

        if (inner && !options.allowBoundaryBridge && TouchesBoundary(keep) &&
            TouchesBoundary(remove)) {
            return MeshEditStatus::InvalidNeighborhood;
        }

        const bool firstLoose = IsBoundary(keep, c) && IsBoundary(remove, c);
        const bool secondLoose = !inner || (IsBoundary(keep, d) && IsBoundary(remove, d));
        if (firstLoose && secondLoose) {
            return MeshEditStatus::CollapsesComponent;
        }

        return AllowsCollapse(mesh_.FindEdge(keep, remove)) ? MeshEditStatus::Ok
                                                            : MeshEditStatus::AttributeSeam;
    }

    void CollapseEdge() noexcept {
        const MeshIndexPair ends = mesh_.EdgeVertices(AnyEdge(false));
        const uint32 slot = random_.NextBool() ? 1 : 0;
        const uint32 keep = ends[slot];
        const uint32 remove = ends[1 - slot];
        MeshCollapseOptions options;
        options.allowHoleCollapse = random_.NextBool();
        options.allowBoundaryBridge = random_.NextBool();
        options.allowTetrahedronCollapse = random_.NextBool();
        Renaming renaming(mesh_.GetAllocator());
        REQUIRE(renaming.model.Read(mesh_));
        const MeshIndexPair sides = Sides(keep, remove);
        Rename(renaming, remove, keep);
        const MeshEditStatus expected = ExpectCollapse(keep, remove, options, renaming);
        CHECK(mesh_.CanCollapseEdge(keep, remove, options) == expected);
        const double t = random_.NextDouble01();
        const Vec3d position = Lerp(mesh_.Position(keep), mesh_.Position(remove), t);
        Array<Vec2> values(mesh_.GetAllocator());
        ExpectCollapsedValues(keep, remove, sides, t, values);
        MeshEdgeCollapse collapse;
        if (Count(Collapse, mesh_.CollapseEdge(keep, remove, t, options, collapse), expected)) {
            CHECK(mesh_.Position(keep) == position && collapse.t == t);
            CheckCollapse(collapse, sides, keep, remove);
            AdoptCollapse(renaming, sides, keep, remove);
            for (const uint32 triangle : mesh_.VertexTriangles(keep)) {
                CHECK(IsClose(CornerValue(triangle, keep), values[triangle]));
            }
        }
    }

    static bool IsClose(const Vec2& left, const Vec2& right) noexcept {
        return math::Abs(left.x - right.x) < 1.0e-2f && math::Abs(left.y - right.y) < 1.0e-2f;
    }

    // 값이 없는 코너는 (-1, -1)이다. 채운 값은 모두 0 이상이다.
    Vec2 CornerValue(uint32 triangle, uint32 vertex) const noexcept {
        const MeshUvOverlay& uv = *mesh_.Attributes().UvLayer(0);
        const uint32 element = uv.ElementAt(triangle, vertex);
        return element == InvalidMeshId ? Vec2(-1, -1) : uv.GetValue(element);
    }

    // 접은 뒤 삼각형마다 keep에서 가질 UV다. 없어질 두 삼각형과 원소를 나눠 쓰던 코너만 섞인다.
    void ExpectCollapsedValues(uint32 keep, uint32 remove, const MeshIndexPair& sides, double t,
                               Array<Vec2>& values) const noexcept {
        const MeshUvOverlay& uv = *mesh_.Attributes().UvLayer(0);
        REQUIRE(values.TryResize(mesh_.TriangleIdLimit()));
        for (const uint32 triangle : mesh_.Triangles()) {
            const MeshIndexTriple corners = mesh_.TriangleVertices(triangle);
            if (!corners.Contains(keep) && !corners.Contains(remove)) {
                continue;
            }

            const uint32 vertex = corners.Contains(keep) ? keep : remove;
            values[triangle] = CornerValue(triangle, vertex);
            for (const uint32 side : sides.ids) {
                if (side != InvalidMeshId && uv.IsTriangleSet(side) && uv.IsTriangleSet(triangle) &&
                    uv.ElementAt(side, vertex) == uv.ElementAt(triangle, vertex)) {
                    const Vec2 kept = CornerValue(side, keep);
                    const Vec2 lost = CornerValue(side, remove);
                    const float ratio = static_cast<float>(t);
                    values[triangle] = Vec2(kept.x + (lost.x - kept.x) * ratio,
                                            kept.y + (lost.y - kept.y) * ratio);
                }
            }
        }
    }

    // 접기의 결과 구조체다. 정답은 아직 접기 전이다.
    void CheckCollapse(const MeshEdgeCollapse& collapse, const MeshIndexPair& sides, uint32 keep,
                       uint32 remove) const noexcept {
        CHECK(collapse.keptVertex == keep && collapse.removedVertex == remove);
        CHECK(!mesh_.IsEdge(collapse.removedEdge));
        CHECK(sides.Contains(collapse.removedTriangles[0]) &&
              sides.Contains(collapse.removedTriangles[1]));
        CHECK((sides[1] == InvalidMeshId) == (collapse.removedTriangles[1] == InvalidMeshId));
        for (uint32 side = 0; side < 2; ++side) {
            const uint32 triangle = collapse.removedTriangles[side];
            const uint32 opposing =
                triangle == InvalidMeshId ? InvalidMeshId : Opposing(triangle, keep, remove);
            CHECK(collapse.opposingVertices[side] == opposing);
            const bool stays = opposing != InvalidMeshId && mesh_.IsVertex(opposing);
            CHECK(collapse.keptEdges[side] ==
                  (stays ? mesh_.FindEdge(keep, opposing) : InvalidMeshId));
        }
    }

    // 접은 결과를 정답으로 삼는다. 없어진 삼각형의 셋째 정점이 홀로 남았으면 함께 지운다.
    void AdoptCollapse(const Renaming& renaming, const MeshIndexPair& sides, uint32 keep,
                       uint32 remove) noexcept {
        MeshIndexTriple opposing;
        opposing[0] = Opposing(sides[0], keep, remove);
        opposing[1] = sides[1] == InvalidMeshId ? opposing[0] : Opposing(sides[1], keep, remove);
        opposing[2] = opposing[0];
        Adopt(renaming);
        model_.DropIsolated(opposing);
    }

    void Adopt(const Renaming& renaming) noexcept {
        for (uint32 triangle = 0; triangle < model_.TriangleLimit(); ++triangle) {
            model_.SetTriangle(triangle, renaming.model.Triangle(triangle));
        }

        for (uint32 vertex = 0; vertex < model_.VertexLimit(); ++vertex) {
            model_.SetVertex(vertex, renaming.model.IsVertex(vertex));
        }
    }

    // 삼각형이 도는 차례로 준 경계 모서리의 두 정점이다.
    MeshIndexPair Oriented(uint32 edge) const noexcept {
        const MeshIndexPair ends = mesh_.EdgeVertices(edge);
        const MeshIndexTriple corners = model_.Triangle(Sides(ends[0], ends[1])[0]);
        const bool forward = corners[(corners.IndexOf(ends[0]) + 1) % 3] == ends[1];
        return forward ? ends : MeshIndexPair{{ends[1], ends[0]}};
    }

    void MergeEdges() noexcept {
        const uint32 keep = AnyEdge(true);
        const uint32 discard = AnyEdge(true);
        if (keep == InvalidMeshId || keep == discard) {
            return;
        }

        const MeshIndexPair kept = Oriented(keep);
        const MeshIndexPair ends = Oriented(discard);
        const MeshIndexPair removed{{ends[1], ends[0]}};
        Renaming renaming(mesh_.GetAllocator());
        REQUIRE(renaming.model.Read(mesh_));
        // 한 짝의 이름을 바꾸고 나면 다른 짝의 없어질 정점도 바뀌었을 수 있다.
        if (removed[0] != kept[0]) {
            Rename(renaming, removed[0], kept[0]);
        }

        const uint32 second = removed[1] == removed[0] ? kept[0] : removed[1];
        if (second != kept[1]) {
            Rename(renaming, second, kept[1]);
        }

        MeshEditStatus expected = MeshEditStatus::Ok;
        if (kept[0] == ends[0] || kept[1] == ends[1]) {
            expected = MeshEditStatus::OrientationMismatch;
        } else if (renaming.degenerate != 0 || Folds(renaming.model) ||
                   !IsManifold(renaming.model)) {
            expected = MeshEditStatus::InvalidNeighborhood;
        } else if (Turns(kept[0], removed[0], {{kept[1], removed[1]}}) ||
                   Turns(kept[1], removed[1], {{kept[0], removed[0]}})) {
            expected = MeshEditStatus::OrientationMismatch;
        }

        MeshEdgeMergeOptions options;
        options.checkPositions = false;
        MeshEdgeMerge merge;
        if (Count(MergeEdge, mesh_.MergeEdges(keep, discard, 0.5, options, merge), expected)) {
            CHECK(merge.keptEdge == keep && merge.removedEdge == discard && merge.t == 0.5);
            CHECK(merge.keptVertices == kept);
            for (uint32 end = 0; end < 2; ++end) {
                CHECK(merge.removedVertices[end] ==
                      (removed[end] == kept[end] ? InvalidMeshId : removed[end]));
            }

            Adopt(renaming);
        }
    }

    void MergeVertices() noexcept {
        const uint32 keep = AnyVertex();
        const uint32 remove = AnyVertex();
        if (keep == remove) {
            return;
        }

        Renaming renaming(mesh_.GetAllocator());
        REQUIRE(renaming.model.Read(mesh_));
        const MeshIndexPair sides = Sides(keep, remove);
        const bool bothUsed =
            model_.CountVertexUses(keep) != 0 && model_.CountVertexUses(remove) != 0;
        const bool bothBoundary = TouchesBoundary(keep) && TouchesBoundary(remove);
        Rename(renaming, remove, keep);
        bool shares = false;
        for (uint32 other = 0; other < model_.VertexLimit(); ++other) {
            shares = shares || Shares(keep, remove, other);
        }

        MeshVertexMergeOptions options;
        options.allowInteriorBowties = random_.NextBool();
        MeshVertexMerge merge;
        // 판정은 메시가 바뀌기 전의 층을 본다.
        MeshEditStatus connected = MeshEditStatus::Ok;
        if (sides[0] != InvalidMeshId) {
            MeshCollapseOptions everything;
            everything.allowHoleCollapse = true;
            everything.allowBoundaryBridge = true;
            everything.allowTetrahedronCollapse = true;
            connected = ExpectCollapse(keep, remove, everything, renaming);
        }

        const bool turns = Turns(keep, remove, {});
        const Vec3d position = Lerp(mesh_.Position(keep), mesh_.Position(remove), 0.25);
        const MeshEditStatus status = mesh_.MergeVertices(keep, remove, 0.25, options, merge);
        MeshEditStatus expected = connected;
        if (sides[0] == InvalidMeshId && shares) {
            expected = !IsManifold(renaming.model) || Folds(renaming.model)
                           ? MeshEditStatus::InvalidNeighborhood
                       : turns ? MeshEditStatus::OrientationMismatch
                               : MeshEditStatus::Ok;
        } else if (sides[0] == InvalidMeshId && bothUsed && !bothBoundary &&
                   !options.allowInteriorBowties) {
            expected = MeshEditStatus::CreatesBowtie;
        }

        if (!Count(MergeVertex, status, expected)) {
            return;
        }

        CHECK(merge.keptVertex == keep && merge.removedVertex == remove && merge.t == 0.25);
        CHECK(mesh_.Position(keep) == position);
        if (sides[0] != InvalidMeshId) {
            CHECK(merge.kind == MeshVertexMergeKind::EdgeCollapsed);
            CheckCollapse(merge.collapse, sides, keep, remove);
            AdoptCollapse(renaming, sides, keep, remove);
        } else {
            CHECK(merge.kind == (shares ? MeshVertexMergeKind::EdgesMerged
                                        : MeshVertexMergeKind::VerticesJoined));
            Adopt(renaming);
        }
    }

    void SplitOneVertex() noexcept {
        const uint32 vertex = AnyVertex();
        Array<uint32> triangles(mesh_.GetAllocator());
        for (const uint32 triangle : mesh_.VertexTriangles(vertex)) {
            if (random_.NextBool()) {
                CHECK(triangles.TryPushBack(triangle));
            }
        }

        MeshVertexSplit split;
        if (!Count(SplitVertex, mesh_.SplitVertex(vertex, triangles.View(), split),
                   triangles.IsEmpty() ? MeshEditStatus::InvalidValue : MeshEditStatus::Ok)) {
            return;
        }

        CHECK(!model_.IsVertex(split.newVertex) && split.vertex == vertex);
        model_.SetVertex(split.newVertex, true);
        for (const uint32 triangle : triangles) {
            model_.SetTriangle(triangle,
                               Renamed(model_.Triangle(triangle), vertex, split.newVertex));
        }
    }

    RandomStream random_;
    StartShape shape_;
    DynamicMesh mesh_;
    DynamicMeshModel model_;
    // 삼각형마다 있어야 할 머티리얼 번호다.
    Array<uint32> materials_;
    uint32 accepted_ = 0;
    uint32 succeeded_[OperationCount] = {};
};

TEST(DynamicMeshRandom_EdgeEditsMatchTheModel) {
    for (uint64 seed = 1; seed <= 2; ++seed) {
        SystemAllocator allocator;
        RandomEdgeEditor(seed, StartShape::Grid, allocator).Run();
        RandomEdgeEditor(seed, StartShape::Octahedron, allocator).Run();
        RandomEdgeEditor(seed, StartShape::Tetrahedron, allocator).Run();
    }
}

} // namespace dynamic_mesh_random_edge_tests_file
