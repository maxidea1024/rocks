#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <MeshModelingTools/SkinnedEditMesh.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 중인 메시의 기록, 적용 표시, 버리기 시험이다(Docs/Design/MeshModeling 3.5절).
namespace skinned_edit_mesh_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

struct Fixture {
    bool Start() noexcept {
        DynamicMesh cube(allocator);
        if (!editing.Start() || !BuildCubeMesh(cube, 10.0) || !edited.Load(Move(cube))) {
            return false;
        }

        rest = edited.Mesh().Position(0).x;
        edited.SetOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { ++notices; }));
        return true;
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    // 정점 0을 x로 옮겨 되돌리기 하나로 넘긴다. applies면 같은 Transaction에서 적용했다고 적는다.
    Result<void> Move0(double x, bool applies = false) noexcept {
        DynamicMesh next(allocator);
        if (auto copied = next.CopyFrom(edited.Mesh()); !copied) {
            return copied;
        }

        (void)next.SetPosition(0, {x, 0.0, 0.0});
        auto token = History().BeginToken("Move");
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        if (auto committed = edited.Commit(Move(next)); !committed) {
            return committed;
        }

        if (applies) {
            if (auto noted = edited.NoteApplied(); !noted) {
                return noted;
            }
        }

        return token.Value().End();
    }

    double X() const noexcept {
        return edited.Mesh().Position(0).x;
    }

    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ObjectRegistry registry{allocator, types, {0x53454D54, 1}};
    RegistryEditing editing{allocator, registry, registry.OwnerAccess(), {}};
    SkinnedEditMesh edited{allocator, editing.History()};
    double rest = 0.0;
    uint32 notices = 0;
};

TEST(SkinnedEditMesh_CommitsAreUndone) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(fixture.edited.UnappliedCount() == 0);
    const uint64 revision = fixture.edited.Revision();
    REQUIRE(fixture.Move0(50.0));
    REQUIRE(fixture.Move0(60.0));
    CHECK(fixture.X() == 60.0 && fixture.edited.UnappliedCount() == 2);
    CHECK(fixture.notices == 2 && fixture.edited.Revision() == revision + 2);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.X() == 50.0 && fixture.edited.UnappliedCount() == 1);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.X() == fixture.rest && fixture.edited.UnappliedCount() == 0);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.X() == 50.0 && fixture.edited.UnappliedCount() == 1);
    CHECK(fixture.notices == 5);

    // 같은 메시는 기록하지 않는다.
    const usize undos = fixture.History().UndoCount();
    REQUIRE(fixture.Move0(50.0));
    CHECK(fixture.History().UndoCount() == undos && fixture.edited.UnappliedCount() == 1);

    // 열린 Transaction 밖에서는 넘길 수 없고 메시는 그대로다.
    DynamicMesh next(fixture.allocator);
    REQUIRE(next.CopyFrom(fixture.edited.Mesh()));
    REQUIRE(next.SetPosition(0, {1.0, 0.0, 0.0}) == MeshEditStatus::Ok);
    CHECK(!fixture.edited.Commit(Move(next)));
    CHECK(fixture.X() == 50.0 && fixture.edited.UnappliedCount() == 1);
}

TEST(SkinnedEditMesh_ApplyingMovesTheBase) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Move0(50.0));
    REQUIRE(fixture.Move0(60.0, true));
    CHECK(fixture.edited.UnappliedCount() == 0);
    REQUIRE(fixture.Move0(70.0));
    CHECK(fixture.edited.UnappliedCount() == 1);

    // 버리면 적용한 메시로 간다.
    REQUIRE(fixture.edited.Discard("Discard Mesh Changes"));
    CHECK(fixture.X() == 60.0 && fixture.edited.UnappliedCount() == 0);
    CHECK(fixture.History().NextUndoTitle() == "Discard Mesh Changes");
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.X() == 70.0 && fixture.edited.UnappliedCount() == 1);

    // 적용까지 되돌리면 수와 기준이 그 전으로 간다.
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.X() == 50.0 && fixture.edited.UnappliedCount() == 1);
    REQUIRE(fixture.edited.Discard("Discard Mesh Changes"));
    CHECK(fixture.X() == fixture.rest);
    // 남은 변경이 없으면 기록하지 않는다.
    const usize undos = fixture.History().UndoCount();
    REQUIRE(fixture.edited.Discard("Discard Mesh Changes"));
    CHECK(fixture.History().UndoCount() == undos);
}

TEST(SkinnedEditMesh_ApplyingCanBeUndoneTwice) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Move0(50.0, true));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(fixture.History().Undo());
        CHECK(fixture.X() == fixture.rest && fixture.edited.UnappliedCount() == 0);
        REQUIRE(fixture.History().Redo());
        CHECK(fixture.X() == 50.0 && fixture.edited.UnappliedCount() == 0);
    }

    REQUIRE(fixture.Move0(80.0));
    REQUIRE(fixture.edited.Discard("Discard Mesh Changes"));
    CHECK(fixture.X() == 50.0);
}

// 원본의 해시는 적용과 함께 바뀌고 함께 돌아온다. 넘기기와 버리기에는 그대로다.
TEST(SkinnedEditMesh_SourceHashFollowsTheApply) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ContentHash loaded;
    loaded.bytes[0] = 1;
    ContentHash applied;
    applied.bytes[0] = 2;
    DynamicMesh cube(fixture.allocator);
    REQUIRE(cube.CopyFrom(fixture.edited.Mesh()));
    REQUIRE(fixture.edited.Load(Move(cube), loaded));
    REQUIRE(fixture.Move0(50.0));
    CHECK(fixture.edited.SourceHash() == loaded);

    auto token = fixture.History().BeginToken("Apply");
    REQUIRE(token);
    REQUIRE(fixture.edited.NoteApplied(applied));
    REQUIRE(token.Value().End());
    CHECK(fixture.edited.SourceHash() == applied && fixture.edited.UnappliedCount() == 0);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.edited.SourceHash() == loaded && fixture.edited.UnappliedCount() == 1);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.edited.SourceHash() == applied);

    REQUIRE(fixture.Move0(70.0));
    REQUIRE(fixture.edited.Discard("Discard"));
    CHECK(fixture.edited.SourceHash() == applied && fixture.X() == 50.0);
}

TEST(SkinnedEditMesh_LoadingDropsTheOldSteps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Move0(50.0));
    REQUIRE(fixture.Move0(60.0));
    REQUIRE(fixture.History().Undo());
    DynamicMesh other(fixture.allocator);
    REQUIRE(BuildCubeMesh(other, 4.0));
    REQUIRE(fixture.edited.Load(Move(other)));
    CHECK(fixture.edited.UnappliedCount() == 0);
    CHECK(fixture.History().UndoCount() == 0 && fixture.History().RedoCount() == 0);

    // 취소한 Transaction은 메시와 수를 되돌린다.
    const double before = fixture.X();
    auto token = fixture.History().BeginToken("Cancelled");
    REQUIRE(token);
    DynamicMesh next(fixture.allocator);
    REQUIRE(next.CopyFrom(fixture.edited.Mesh()));
    REQUIRE(next.SetPosition(0, {9.0, 0.0, 0.0}) == MeshEditStatus::Ok);
    REQUIRE(fixture.edited.Commit(Move(next)));
    REQUIRE(token.Value().Cancel());
    CHECK(fixture.X() == before && fixture.edited.UnappliedCount() == 0);
}

} // namespace

} // namespace skinned_edit_mesh_tests_file
