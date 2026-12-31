#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellBakeEditWatch.h"
#include "ShellLightingTestSupport.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/PropertyPath.h>

// 굽는 동안의 편집을 보는 시험이다(Docs/Design/Ignis 14.20.9절): 레벨 문서의 판, 끌기,
// Transaction, 에셋 창의 편집, Tryout.
namespace shell_bake_edit_watch_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;

namespace {

constexpr StringView EditedField = "forceNoPrecomputedLighting";

CommandHeader LevelHeader(const LightingScene& scene, uint64 transaction = 0) noexcept {
    CommandHeader header;
    header.document = scene.levels->Document()->Id();
    header.transactionId = transaction;
    return header;
}

FieldValue BoolValue(Allocator& allocator, bool value) noexcept {
    FieldValue made(allocator);
    made.kind = ValueKind::Bool;
    made.boolean = value;
    return made;
}

} // namespace

TEST(ShellBakeEditWatch_SeesLevelEdits) {
    LightingScene scene("shell-bake-edits", "shell-bake-edits-engine");
    REQUIRE(scene.ready);
    ShellBakeEditWatch watch(*scene.levels, scene.tryout);
    CHECK((!watch.TakeEdited() && !watch.IsEditing()));
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    CHECK(watch.TakeEdited());
    CHECK((!watch.TakeEdited() && !watch.IsEditing()));

    World& world = *scene.levels->GetWorld();
    const ObjectHandle targets[] = {world.LevelWorldSettings(world.MainLevel())};
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(world.Objects(), world.Access(), targets[0], EditedField, path));
    EditCommands& commands = scene.levels->Commands();
    const FieldValue on = BoolValue(scene.env.allocator, true);
    REQUIRE(commands.SetProperty(LevelHeader(scene), targets, path.View(), on).IsSuccess());
    CHECK((watch.TakeEdited() && !watch.TakeEdited()));
    REQUIRE(commands.Undo(LevelHeader(scene)).IsSuccess());
    CHECK(watch.TakeEdited());

    // 이미 아는 편집은 세지 않는다.
    REQUIRE(commands.Redo(LevelHeader(scene)).IsSuccess());
    watch.Start();
    CHECK(!watch.TakeEdited());

    // 끌기는 놓을 때까지 끝나지 않은 편집이다.
    const FieldValue off = BoolValue(scene.env.allocator, false);
    const CommandResult drag = commands.BeginInteractive(LevelHeader(scene), targets, path.View());
    REQUIRE(drag.IsSuccess());
    CHECK(watch.IsEditing());
    const CommandHeader dragHeader = LevelHeader(scene, drag.transactionId);
    REQUIRE(commands.UpdateInteractive(dragHeader, off).IsSuccess());
    CHECK(watch.IsEditing());
    REQUIRE(commands.CommitInteractive(dragHeader, off).IsSuccess());
    CHECK((!watch.IsEditing() && watch.TakeEdited()));

    // 여러 명령을 묶는 Transaction도 그렇다. 취소해도 끝난 것이다.
    const CommandResult group = commands.BeginTransaction(LevelHeader(scene), "Edit");
    REQUIRE(group.IsSuccess());
    CHECK(watch.IsEditing());
    REQUIRE(commands.CancelTransaction(LevelHeader(scene, group.transactionId)).IsSuccess());
    CHECK(!watch.IsEditing());

    // 문서를 거치지 않은 편집은 알려 준 것을 한 번 센다.
    watch.NoteEdited();
    CHECK((watch.TakeEdited() && !watch.TakeEdited()));
    watch.NoteEdited();
    watch.Start();
    CHECK(!watch.TakeEdited());

    scene.tryout.inProgress = true;
    CHECK(watch.IsEditing());
    scene.tryout.inProgress = false;
    CHECK(!watch.IsEditing());
    (void)watch.TakeEdited();

    // 같은 레벨을 다시 열어도 다른 World다.
    REQUIRE(scene.levels->Close(true));
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    CHECK(watch.TakeEdited());
}

TEST(ShellBakeEditWatch_SeesAssetEdits) {
    LightingScene scene("shell-bake-asset-edits", "shell-bake-asset-edits-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    ShellBakeEditWatch watch(*scene.levels, scene.tryout);
    watch.Start();
    {
        ShellAssetEditing editing(scene.env.allocator, scene.base.session, *scene.levels);
        watch.SetAssetEditing(&editing.Editing());
        // 시작하지 못한 에셋 편집은 끝나지 않은 편집이 아니다.
        CHECK(!watch.IsEditing());
        REQUIRE(editing.Start());
        auto opened = editing.Open(FixedId(LightingDataId));
        REQUIRE(opened);
        CHECK(!watch.IsEditing());

        CommandHeader header;
        header.document = opened.Value()->Id();
        const CommandResult group = editing.Commands().BeginTransaction(header, "Edit");
        REQUIRE(group.IsSuccess());
        CHECK(watch.IsEditing());
        header.transactionId = group.transactionId;
        REQUIRE(editing.Commands().EndTransaction(header).IsSuccess());
        CHECK(!watch.IsEditing());
        // 에셋을 고친 것은 세션이 스스로 안다.
        CHECK(!watch.TakeEdited());
        watch.SetAssetEditing(nullptr);
    }

    CHECK(!watch.IsEditing());
}

} // namespace shell_bake_edit_watch_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
