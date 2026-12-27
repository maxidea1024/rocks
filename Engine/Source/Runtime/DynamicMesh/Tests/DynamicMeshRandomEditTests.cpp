// 기본 연산을 섞어 하며 정답 구현과 맞대는 시험이다(Docs/Design/DynamicMesh 5.8절).
#include "DynamicMeshModel.h"
#include "DynamicMeshTestSupport.h"

#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_random_edit_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr uint32 Steps = 4000;
constexpr uint32 VertexRange = 14;
constexpr uint32 TriangleRange = 40;
constexpr uint32 CompactEvery = 500;
// 둘레 조회는 느리므로 몇 걸음마다 본다.
constexpr uint32 AroundEvery = 5;
constexpr uint32 CornerDraws = 4;

// 정답 구현이 삼각형을 받아들이는지다. replaced는 바꿀 삼각형이다.
MeshEditStatus Expect(const DynamicMeshModel& model, const MeshIndexTriple& vertices,
                      uint32 replaced) noexcept {
    for (const uint32 vertex : vertices.ids) {
        if (!model.IsVertex(vertex)) {
            return MeshEditStatus::NotAVertex;
        }
    }

    for (uint32 side = 0; side < 3; ++side) {
        if (vertices[side] == vertices[(side + 1) % 3]) {
            return MeshEditStatus::RepeatedVertex;
        }
    }

    for (uint32 side = 0; side < 3; ++side) {
        if (model.CountEdgeUses(vertices[side], vertices[(side + 1) % 3], replaced) >= 2) {
            return MeshEditStatus::NonmanifoldEdge;
        }
    }

    return MeshEditStatus::Ok;
}

class RandomEditor {
public:
    RandomEditor(uint64 seed, Allocator& allocator) noexcept
        : random_(seed), mesh_(allocator), model_(allocator) {
    }

    void Run() noexcept {
        for (uint32 step = 1; step <= Steps; ++step) {
            Edit();
            const bool matched =
                model_.Matches(mesh_) && (step % AroundEvery != 0 || model_.MatchesAround(mesh_));
            CHECK(matched);
            if (!matched || !IsSound(mesh_)) {
                return;
            }

            if (step % CompactEvery == 0) {
                REQUIRE(mesh_.Compact());
                REQUIRE(IsSound(mesh_) && mesh_.IsCompact() && model_.Read(mesh_));
            }
        }

        CheckCopies();
        CHECK(accepted_ > Steps / 4 && refused_ > Steps / 20);
    }

private:
    // 구멍과 나비 넥타이가 많은 메시를 베끼고 붙인다.
    void CheckCopies() noexcept {
        DynamicMesh copy(mesh_.GetAllocator());
        REQUIRE(copy.CopyFrom(mesh_));
        CHECK(IsSound(copy) && IsSameMesh(copy, mesh_));
        MeshAppendOffsets offsets;
        REQUIRE(copy.Append(mesh_, offsets));
        CHECK(IsSound(copy) && copy.TriangleCount() == mesh_.TriangleCount() * 2);
        DynamicMeshModel doubled(mesh_.GetAllocator());
        REQUIRE(doubled.Read(copy));
        CHECK(doubled.Matches(copy) && doubled.MatchesAround(copy));
    }

    MeshIndexTriple Corners() noexcept {
        MeshIndexTriple corners;
        for (uint32& corner : corners.ids) {
            // 없는 정점도 가끔 고르되, 대부분은 있는 정점을 고른다.
            for (uint32 draw = 0; draw < CornerDraws; ++draw) {
                corner = random_.NextUInt32Below(VertexRange);
                if (model_.IsVertex(corner)) {
                    break;
                }
            }
        }

        return corners;
    }

    void Count(MeshEditStatus status, MeshEditStatus expected) noexcept {
        CHECK(status == expected);
        (status == MeshEditStatus::Ok ? accepted_ : refused_) += 1;
    }

    void Edit() noexcept {
        const uint32 vertex = random_.NextUInt32Below(VertexRange);
        const uint32 triangle = random_.NextUInt32Below(TriangleRange);
        const IsolatedVertices isolated =
            random_.NextBool() ? IsolatedVertices::Remove : IsolatedVertices::Keep;
        switch (random_.NextUInt32Below(20)) {
        case 0:
        case 1:
        case 7:
        case 8:
        case 9: {
            const bool taken = model_.IsVertex(vertex);
            Count(mesh_.InsertVertex(vertex, Vec3d(vertex, 0, 0)),
                  taken ? MeshEditStatus::AlreadyExists : MeshEditStatus::Ok);
            model_.SetVertex(vertex, true);
            return;
        }
        case 2:
            RemoveVertex(vertex);
            return;
        case 3:
            RemoveTriangle(triangle, isolated);
            return;
        case 4:
        case 5:
            SetTriangle(triangle, isolated);
            return;
        case 6:
            Reverse(triangle);
            return;
        case 10:
            InsertTriangle(triangle);
            return;
        case 11:
            // 드물게 메시 전체를 바꾼다.
            if (triangle == 0) {
                mesh_.ReverseOrientation();
                for (uint32 each = 0; each < model_.TriangleLimit(); ++each) {
                    ReverseModel(each);
                }
            } else if (triangle == 1) {
                uint32 isolatedCount = 0;
                for (uint32 each = 0; each < model_.VertexLimit(); ++each) {
                    if (model_.IsVertex(each) && model_.CountVertexUses(each) == 0) {
                        ++isolatedCount;
                        model_.SetVertex(each, false);
                    }
                }

                CHECK(mesh_.RemoveIsolatedVertices() == isolatedCount);
            }

            return;
        default:
            AddTriangle();
            return;
        }
    }

    void AddTriangle() noexcept {
        const MeshIndexTriple corners = Corners();
        const MeshEditStatus expected = Expect(model_, corners, InvalidMeshId);
        uint32 added = InvalidMeshId;
        Count(mesh_.AddTriangle(corners, added), expected);
        if (expected == MeshEditStatus::Ok) {
            CHECK(!model_.IsTriangle(added));
            model_.SetTriangle(added, corners);
        }
    }

    void InsertTriangle(uint32 triangle) noexcept {
        const MeshIndexTriple corners = Corners();
        const MeshEditStatus expected = model_.IsTriangle(triangle)
                                            ? MeshEditStatus::AlreadyExists
                                            : Expect(model_, corners, InvalidMeshId);
        Count(mesh_.InsertTriangle(triangle, corners), expected);
        if (expected == MeshEditStatus::Ok) {
            model_.SetTriangle(triangle, corners);
        }
    }

    void RemoveVertex(uint32 vertex) noexcept {
        const bool alive = model_.IsVertex(vertex);
        Count(mesh_.RemoveVertex(vertex), alive ? MeshEditStatus::Ok : MeshEditStatus::NotAVertex);
        if (!alive) {
            return;
        }

        for (uint32 triangle = 0; triangle < model_.TriangleLimit(); ++triangle) {
            if (model_.IsTriangle(triangle) && model_.Triangle(triangle).Contains(vertex)) {
                model_.SetTriangle(triangle, MeshIndexTriple{});
            }
        }

        model_.SetVertex(vertex, false);
    }

    void RemoveTriangle(uint32 triangle, IsolatedVertices isolated) noexcept {
        const bool alive = model_.IsTriangle(triangle);
        Count(mesh_.RemoveTriangle(triangle, isolated),
              alive ? MeshEditStatus::Ok : MeshEditStatus::NotATriangle);
        if (alive) {
            Replace(triangle, MeshIndexTriple{}, isolated);
        }
    }

    void SetTriangle(uint32 triangle, IsolatedVertices isolated) noexcept {
        const MeshIndexTriple corners = Corners();
        const MeshEditStatus expected = model_.IsTriangle(triangle)
                                            ? Expect(model_, corners, triangle)
                                            : MeshEditStatus::NotATriangle;
        Count(mesh_.SetTriangle(triangle, corners, isolated), expected);
        if (expected == MeshEditStatus::Ok) {
            Replace(triangle, corners, isolated);
        }
    }

    void Replace(uint32 triangle, const MeshIndexTriple& corners,
                 IsolatedVertices isolated) noexcept {
        const MeshIndexTriple before = model_.Triangle(triangle);
        model_.SetTriangle(triangle, corners);
        if (isolated == IsolatedVertices::Remove) {
            model_.DropIsolated(before);
        }
    }

    void Reverse(uint32 triangle) noexcept {
        const bool alive = model_.IsTriangle(triangle);
        Count(mesh_.ReverseTriangle(triangle),
              alive ? MeshEditStatus::Ok : MeshEditStatus::NotATriangle);
        ReverseModel(triangle);
    }

    void ReverseModel(uint32 triangle) noexcept {
        if (model_.IsTriangle(triangle)) {
            const MeshIndexTriple corners = model_.Triangle(triangle);
            model_.SetTriangle(triangle, {{corners[1], corners[0], corners[2]}});
        }
    }

    RandomStream random_;
    DynamicMesh mesh_;
    DynamicMeshModel model_;
    uint32 accepted_ = 0;
    uint32 refused_ = 0;
};

TEST(DynamicMeshRandom_BasicEditsMatchTheModel) {
    for (uint64 seed = 1; seed <= 4; ++seed) {
        SystemAllocator allocator;
        RandomEditor(seed, allocator).Run();
    }
}

} // namespace dynamic_mesh_random_edit_tests_file
