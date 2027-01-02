#include <LevelMeshBatching/MeshBatchGroups.h>

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 모은 메시를 나누는 순수 함수의 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절 4–7):
// 입력 순서와 상관없는 결과, 묶음 안의 순서, custom data 채우기, 혼자 남는 입력, 할당 실패.
namespace rocks::mesh_batch_test::mesh_batch_groups_file {

namespace {

using mesh_batch::GroupMeshes;
using mesh_batch::MeshBatchSet;
using mesh_batch::SourceMesh;

constexpr uint8 FirstRecord = 1;
constexpr uint8 SecondRecord = 2;

Transform Marked(double x) noexcept {
    Transform out;
    out.translation = Vec3d(x, 0.0, 0.0);
    return out;
}

bool Add(Array<SourceMesh>& meshes, uint8 record, uint64 actor, const char* name, double x,
         bool standsAlone = false) noexcept {
    SourceMesh mesh(meshes.GetAllocator());
    mesh.actor = Guid{1, actor};
    mesh.standsAlone = standsAlone;
    return mesh.name.TryAssign(name) && mesh.record.TryPushBack(record) &&
           mesh.transforms.TryPushBack(Marked(x)) && meshes.TryPushBack(Move(mesh));
}

// 같은 네 메시를 순서만 바꿔 넣는다.
bool AddAll(Array<SourceMesh>& meshes, bool reversed) noexcept {
    if (!reversed) {
        return Add(meshes, FirstRecord, 1, "A", 1.0) && Add(meshes, FirstRecord, 1, "B", 2.0) &&
               Add(meshes, FirstRecord, 2, "A", 3.0) && Add(meshes, SecondRecord, 3, "A", 4.0);
    }

    return Add(meshes, SecondRecord, 3, "A", 4.0) && Add(meshes, FirstRecord, 2, "A", 3.0) &&
           Add(meshes, FirstRecord, 1, "B", 2.0) && Add(meshes, FirstRecord, 1, "A", 1.0);
}

} // namespace

TEST(MeshBatchGroups_InputOrderDoesNotMatter) {
    SystemAllocator allocator;
    Array<SourceMesh> meshes(allocator);
    Array<SourceMesh> reversed(allocator);
    REQUIRE(AddAll(meshes, false) && AddAll(reversed, true));
    MeshBatchSet first(allocator);
    MeshBatchSet second(allocator);
    REQUIRE(GroupMeshes(allocator, meshes, first));
    REQUIRE(GroupMeshes(allocator, reversed, second));
    CHECK(first.key == second.key && first.key != Guid{});
    CHECK(first.instances == 4 && second.instances == 4);
    REQUIRE(first.batches.Size() == 2 && second.batches.Size() == 2);
    usize ordered = 0;
    for (usize index = 0; index < first.batches.Size(); ++index) {
        CHECK(first.batches[index].node == second.batches[index].node);
        CHECK(first.batches[index].name.View() == second.batches[index].name.View());
        CHECK(first.batches[index].name.View().StartsWith("MeshBatch_"));
        const auto& transforms = first.batches[index].transforms;
        if (transforms.Size() == 3) {
            // Actor, 컴포넌트 이름 순서다.
            ordered += transforms[0].translation.x == 1.0 && transforms[1].translation.x == 2.0 &&
                               transforms[2].translation.x == 3.0
                           ? 1
                           : 0;
        }
    }

    CHECK(ordered == 1);
    CHECK(first.batches[0].node != first.batches[1].node);
    CHECK(first.batches[0].name.View() != first.batches[1].name.View());
}

TEST(MeshBatchGroups_KeyFollowsContent) {
    SystemAllocator allocator;
    Array<SourceMesh> meshes(allocator);
    REQUIRE(AddAll(meshes, false));
    MeshBatchSet base(allocator);
    REQUIRE(GroupMeshes(allocator, meshes, base));

    // 자리 하나가 다르다.
    Array<SourceMesh> moved(allocator);
    REQUIRE(AddAll(moved, false));
    moved[0].transforms[0].translation.y = 1.0;
    MeshBatchSet changed(allocator);
    REQUIRE(GroupMeshes(allocator, moved, changed));
    CHECK(changed.key != base.key);
    REQUIRE(changed.batches.Size() == base.batches.Size());
    for (usize index = 0; index < base.batches.Size(); ++index) {
        CHECK(changed.batches[index].node == base.batches[index].node);
    }

    // 원본 Actor의 번호만 다르고 순서가 같으면 내용이 같다.
    Array<SourceMesh> renamed(allocator);
    REQUIRE(AddAll(renamed, false));
    renamed[3].actor = Guid{9, 9};
    REQUIRE(GroupMeshes(allocator, renamed, changed));
    CHECK(changed.key == base.key);

    Array<SourceMesh> none(allocator);
    REQUIRE(GroupMeshes(allocator, none, changed));
    CHECK(changed.batches.IsEmpty() && changed.instances == 0);
    CHECK(changed.key != base.key);
}

TEST(MeshBatchGroups_CustomDataIsPadded) {
    SystemAllocator allocator;
    Array<SourceMesh> meshes(allocator);
    REQUIRE(Add(meshes, FirstRecord, 1, "A", 1.0) && Add(meshes, FirstRecord, 2, "A", 2.0) &&
            Add(meshes, FirstRecord, 3, "A", 3.0));
    meshes[1].customFloats = 2;
    REQUIRE(meshes[1].customData.TryPushBack(5.0f) && meshes[1].customData.TryPushBack(6.0f));
    meshes[2].customFloats = 1;
    REQUIRE(meshes[2].customData.TryPushBack(7.0f));
    MeshBatchSet out(allocator);
    REQUIRE(GroupMeshes(allocator, meshes, out));
    REQUIRE(out.batches.Size() == 1);
    CHECK(out.batches[0].customFloats == 2);
    constexpr float Expected[] = {0.0f, 0.0f, 5.0f, 6.0f, 7.0f, 0.0f};
    constexpr usize Count = sizeof(Expected) / sizeof(Expected[0]);
    REQUIRE(out.batches[0].customData.Size() == Count);
    for (usize index = 0; index < Count; ++index) {
        CHECK(out.batches[0].customData[index] == Expected[index]);
    }
}

TEST(MeshBatchGroups_StandingAloneIsNotJoined) {
    SystemAllocator allocator;
    Array<SourceMesh> meshes(allocator);
    REQUIRE(Add(meshes, FirstRecord, 1, "A", 1.0, true) &&
            Add(meshes, FirstRecord, 1, "B", 2.0, true) && Add(meshes, FirstRecord, 2, "A", 3.0) &&
            Add(meshes, FirstRecord, 3, "A", 4.0));
    MeshBatchSet out(allocator);
    REQUIRE(GroupMeshes(allocator, meshes, out));
    REQUIRE(out.batches.Size() == 3);
    usize joined = 0;
    for (usize index = 0; index < out.batches.Size(); ++index) {
        joined += out.batches[index].transforms.Size() == 2 ? 1 : 0;
        for (usize other = 0; other < index; ++other) {
            CHECK(out.batches[index].node != out.batches[other].node);
            CHECK(out.batches[index].name.View() != out.batches[other].name.View());
        }
    }

    CHECK(joined == 1);
}

TEST(MeshBatchGroups_AllocationFailuresAreReported) {
    SystemAllocator allocator;
    bool finished = false;
    // 할당이 하나씩 실패할 때마다 오류로 끝나고, 모자라지 않으면 성공한다.
    constexpr uint64 MaxAllocations = 512;
    for (uint64 attempt = 1; attempt <= MaxAllocations && !finished; ++attempt) {
        Array<SourceMesh> meshes(allocator);
        REQUIRE(AddAll(meshes, false));
        test::NFailAllocator failing(allocator);
        failing.FailFromAttempt(attempt);
        MeshBatchSet out(failing);
        auto grouped = GroupMeshes(failing, meshes, out);
        finished = grouped.IsOk();
        CHECK(grouped || grouped.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

} // namespace rocks::mesh_batch_test::mesh_batch_groups_file
