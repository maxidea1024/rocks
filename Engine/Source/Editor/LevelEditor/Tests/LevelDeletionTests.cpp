#include "../Private/LevelScript/LevelScriptFields.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Selection/LevelDeletion.h"
#include "LevelScriptStageTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <World/Component.generated.h>
#include <World/EntityRef.h>
#include <World/SoftEntityId.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>

// 레벨에서 고른 것을 지우기 전에 묻는 시험이다(Docs/Design/LevelScript 11.10절 "지우기 경고"):
// 레벨 스크립트가 가리키지 않으면 바로 지움, 묻고 지움과 취소, 저장되는 참조를 함께 비우고
// 되돌림(고칠 수 없는 필드 포함), 읽지 못한 값, 컴포넌트를 고른 때, 묻는 사이 바뀐 문서와 선택,
// 놓기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_deletion_tests_file {

using namespace level_script_test;
using editor::LevelDeletion;
using editor::OutlinerEditTarget;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::EntityReferenceProbeComponent;

namespace {

constexpr usize DeleteButton = 0;
constexpr usize CancelButton = 1;

struct DeletionBench {
    explicit DeletionBench(AssetEnv& env) noexcept : stage(env) {
        auto made = UniquePtr<LevelDeletion>::TryMake(env.allocator, env.allocator);
        REQUIRE(made);
        deletion = Move(made.Value());
    }

    editor::EditorLevelSession& Levels() noexcept {
        return *stage.bench.scene.levels;
    }

    World& Edited() noexcept {
        return stage.bench.Edited();
    }

    void Select(ObjectHandle object) noexcept {
        const ObjectHandle one[] = {object};
        CHECK(editor::OutlinerActions::Select(
                  editor::MakeOutlinerLevelTarget(stage.allocator, Levels()), one)
                  .IsSuccess());
    }

    void Run(LevelDeletion::DeleteFunction run = {}) noexcept {
        deletion->Run({.source = Levels(),
                       .from = *stage.bench.window.root,
                       .shaper = stage.bench.window.shaper,
                       .run = Move(run)});
    }

    bool Exists(ObjectHandle actor) noexcept {
        return !Edited().GetOwningActor(actor).IsNull() && !Edited().IsPendingDestroy(actor);
    }

    void Undo() noexcept {
        CHECK(Levels().Commands().Undo(stage.bench.scene.Header()).IsSuccess());
    }

    // 레벨 스크립트 아래에 저장되는 참조를 가진 컴포넌트를 둔다.
    ObjectHandle AddProbe(ObjectHandle target) noexcept {
        auto added = Edited().AddComponent<EntityReferenceProbeComponent>(stage.bench.Script());
        CHECK(added);
        const ObjectHandle part = added ? added.Value() : ObjectHandle{};
        auto grown = Edited().With<EntityReferenceProbeComponent>(
            part, [&](EntityReferenceProbeComponent& value) noexcept {
                CHECK(value.keyed.FindOrAdd(int32{7}, SoftEntityId(stage.allocator)));
            });
        CHECK(grown);
        for (const StringView text : SavedPaths) {
            PropertyPathBuffer path;
            Parse(part, text, path);
            const ObjectHandle holders[] = {part};
            CHECK(Levels()
                      .Commands()
                      .SetEntityReference(stage.bench.scene.Header(), holders, path.View(), target)
                      .IsSuccess());
        }

        return part;
    }

    void Parse(ObjectHandle holder, StringView text, PropertyPathBuffer& out) noexcept {
        CHECK(ParsePropertyPath(Edited().Objects(), Edited().Access(), holder, text, out));
    }

    // 명령을 거치지 않고 out이 target을 가리키게 한다(명령이 거부하는 자리에 쓴다).
    void PointDirectly(SoftEntityId& out, ObjectHandle target) noexcept {
        auto made = Edited().MakeEntityRef(stage.allocator, target, Levels().Level());
        REQUIRE(made);
        CHECK(out.Assign(made.Value()));
    }

    ObjectHandle Read(ObjectHandle holder, StringView text) noexcept {
        PropertyPathBuffer path;
        Parse(holder, text, path);
        auto read = editor::ReadEntityReference(Edited(), holder, path.View(), stage.allocator);
        CHECK(read && !read.Value().isMissing);
        return read ? read.Value().object : ObjectHandle{};
    }

    // holder의 저장되는 참조가 모두 object를 가리키는지다(null이면 비었는지).
    bool AllSaved(ObjectHandle holder, ObjectHandle object) noexcept {
        for (const StringView text : SavedPaths) {
            PropertyPathBuffer path;
            Parse(holder, text, path);
            auto read = editor::ReadEntityReference(Edited(), holder, path.View(), stage.allocator);
            if (!read || read.Value().isMissing || read.Value().object != object) {
                return false;
            }
        }

        return true;
    }

    static constexpr StringView SavedPaths[] = {"target", "keyed[7]"};

    StageBench stage;
    UniquePtr<LevelDeletion> deletion;
};

} // namespace

TEST(LevelDeletion_DeletesWithoutAsking) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle other = bench.stage.Spawn("Other");
    bench.stage.Point(bench.stage.gate);
    bench.Select(other);
    const usize records = bench.stage.bench.Records();
    bench.Run();
    CHECK(bench.deletion->Dialog() == nullptr);
    CHECK(!bench.Exists(other));
    CHECK(bench.stage.bench.Records() == records + 1);
    CHECK(bench.Exists(bench.stage.gate));
}

TEST(LevelDeletion_AsksForAReferencedActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    bench.stage.Point(gate);
    bench.Select(gate);
    const usize records = bench.stage.bench.Records();
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    // 묻는 동안에는 지우지 않고, 다시 불러도 창은 하나다.
    ui::CustomDialog* const dialog = bench.deletion->Dialog();
    bench.Run();
    CHECK(bench.deletion->Dialog() == dialog);
    CHECK(bench.Exists(gate));

    REQUIRE(dialog->PressButton(CancelButton));
    CHECK(bench.deletion->Dialog() == nullptr);
    CHECK(bench.Exists(gate));
    CHECK(bench.stage.bench.Records() == records);

    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(!bench.Exists(gate));
    CHECK(bench.stage.bench.Records() == records + 1);
    // 객체 참조는 빈 값으로 읽히고, 되돌리면 다시 이어진다.
    const auto pointed = [&bench]() noexcept {
        auto read = editor::ReadLevelScriptField(bench.Edited(), bench.stage.bench.Script(),
                                                 StageGateId, bench.stage.allocator);
        CHECK(read);
        return read ? read.Value() : ObjectHandle{};
    };
    CHECK(pointed().IsNull());
    bench.Undo();
    CHECK(bench.Exists(gate));
    CHECK(pointed() == gate);
}

TEST(LevelDeletion_ClearsSavedReferences) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle part = bench.AddProbe(gate);
    REQUIRE(bench.AllSaved(part, gate));
    bench.Select(gate);
    const usize records = bench.stage.bench.Records();
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(!bench.Exists(gate));
    CHECK(bench.AllSaved(part, {}));
    // 지우기와 비우기가 실행 취소 하나다.
    CHECK(bench.stage.bench.Records() == records + 1);
    bench.Undo();
    CHECK(bench.Exists(gate));
    CHECK(bench.AllSaved(part, gate));
}

// 사용자가 고칠 수 없는 필드와 InstancedStruct에 담긴 값도 비운다.
TEST(LevelDeletion_ClearsReferencesThatCannotBeEdited) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle script = bench.stage.bench.Script();
    auto shown = bench.Edited().AddComponent<EntityReferenceProbeComponent>(script);
    auto boxed = bench.Edited().AddComponent<CommandShapeProbeComponent>(script);
    REQUIRE(shown && boxed);
    REQUIRE(bench.Edited().With<EntityReferenceProbeComponent>(
        shown.Value(), [&](EntityReferenceProbeComponent& value) noexcept {
            bench.PointDirectly(value.shown, gate);
        }));
    REQUIRE(bench.Edited().With<CommandShapeProbeComponent>(
        boxed.Value(), [&](CommandShapeProbeComponent& value) noexcept {
            CHECK(value.payload.Emplace<SoftEntityId>(env.types,
                                                      bench.Edited().Objects().ObjectAllocator()));
            SoftEntityId* const held = value.payload.Get<SoftEntityId>();
            REQUIRE(held != nullptr);
            bench.PointDirectly(*held, gate);
        }));
    REQUIRE(bench.Read(shown.Value(), "shown") == gate);
    REQUIRE(bench.Read(boxed.Value(), "payload") == gate);

    bench.Select(gate);
    const usize records = bench.stage.bench.Records();
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(!bench.Exists(gate));
    CHECK(bench.Read(shown.Value(), "shown").IsNull());
    CHECK(bench.Read(boxed.Value(), "payload").IsNull());
    CHECK(bench.stage.bench.Records() == records + 1);
    bench.Undo();
    CHECK(bench.Read(shown.Value(), "shown") == gate);
    CHECK(bench.Read(boxed.Value(), "payload") == gate);
}

// 읽지 못한 값이 있으면 찾은 참조가 없어도 묻고, 답에 따라 지운다.
TEST(LevelDeletion_AsksWhenAValueCannotBeRead) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle other = bench.stage.Spawn("Other");
    const RootRef<Object> unreadable =
        MakeUnreadableObject(env.types, bench.Edited(), bench.stage.bench.Script());
    REQUIRE(!unreadable.Handle().IsNull());
    bench.Select(other);
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    REQUIRE(bench.deletion->Dialog()->PressButton(CancelButton));
    CHECK(bench.Exists(other));
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(!bench.Exists(other));
}

TEST(LevelDeletion_RunsTheGivenCommand) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle part = bench.AddProbe(gate);
    bench.Select(gate);
    const usize records = bench.stage.bench.Records();
    uint32 runs = 0;
    // 지우지 못하면 참조도 그대로다.
    bench.Run(
        LevelDeletion::DeleteFunction::CreateLambda([&runs](const OutlinerEditTarget&) noexcept {
            ++runs;
            editor::CommandResult result;
            result.status = editor::CommandStatus::Rejected;
            return result;
        }));
    REQUIRE(bench.deletion->Dialog() != nullptr);
    CHECK(runs == 0);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(runs == 1);
    CHECK(bench.Exists(gate));
    CHECK(bench.AllSaved(part, gate));
    CHECK(bench.stage.bench.Records() == records);
}

TEST(LevelDeletion_DeletesAComponentWithoutAsking) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    auto added = bench.Edited().AddComponent<EntityReferenceProbeComponent>(gate);
    REQUIRE(added);
    bench.stage.Point(gate);
    bench.Select(added.Value());
    bench.Run();
    CHECK(bench.deletion->Dialog() == nullptr);
    CHECK(bench.Exists(gate));
    CHECK(!bench.Exists(added.Value()));
}

// 지운 컴포넌트를 되돌리면 그것을 가리키던 저장된 참조가 다시 풀린다.
TEST(LevelDeletion_UndoRestoresAReferenceToAComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    auto added = bench.Edited().AddComponent<EntityReferenceProbeComponent>(gate);
    REQUIRE(added);
    const ObjectHandle part = bench.AddProbe(added.Value());
    REQUIRE(bench.AllSaved(part, added.Value()));
    bench.Select(added.Value());
    bench.Run();
    REQUIRE(!bench.Exists(added.Value()));
    PropertyPathBuffer path;
    bench.Parse(part, "target", path);
    auto read =
        editor::ReadEntityReference(bench.Edited(), part, path.View(), bench.stage.allocator);
    CHECK(read && read.Value().isMissing);

    bench.Undo();
    const ObjectHandle restored = bench.Read(part, "target");
    CHECK(bench.Exists(restored));
    CHECK(bench.Edited().GetOwningActor(restored) == gate);
    CHECK(bench.AllSaved(part, restored));
}

TEST(LevelDeletion_StopsWhenTheLevelChanged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeletionBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    bench.stage.Point(gate);
    bench.Select(gate);
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    (void)bench.stage.Spawn("Late");
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(bench.Exists(gate));

    // 선택만 바뀌어도 물은 것과 다르다.
    const ObjectHandle other = bench.stage.Spawn("Other");
    bench.Select(gate);
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    bench.Select(other);
    REQUIRE(bench.deletion->Dialog()->PressButton(DeleteButton));
    CHECK(bench.Exists(gate) && bench.Exists(other));
    bench.Select(gate);

    // 놓으면 창이 닫히고 지우지 않는다.
    bench.Run();
    REQUIRE(bench.deletion->Dialog() != nullptr);
    bench.deletion.Reset();
    CHECK(!bench.stage.bench.window.modals->IsOpen());
    CHECK(bench.Exists(gate));
}

} // namespace level_deletion_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
