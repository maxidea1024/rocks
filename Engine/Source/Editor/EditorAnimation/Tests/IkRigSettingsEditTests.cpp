#include "IkRigEditsTestBench.h"

#include <EditorBackend/AssetEditing/AssetStructEditing.h>

// 솔버에 적힌 목표 설정 여러 줄을 함께 고치는 일의 시험이다(Docs/Design/IkRig 6.11절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

// 전신 솔버 하나에 목표 둘을 이은 rig와, 그 설정을 편집하는 것이다.
struct SettingsBench : RigBench {
    SettingsBench() noexcept : settings(env.allocator, documents, fieldEdits) {
        if (!ready) {
            return;
        }

        solver = AddSolver<FullBodyIkSolverDefinition>();
        left = AddGoal("left", "hand_l", Span<const ObjectHandle>(&solver, 1));
        right = AddGoal("right", "hand_r", Span<const ObjectHandle>(&solver, 1));
        ready = settings.Start(document->Id()).IsOk();
    }

    AssetStructPlace Place(Name goal) const noexcept {
        return {solver, "settings.goals", "goal", goal};
    }

    Result<void> ShowBoth() noexcept {
        const AssetStructPlace places[] = {Place(left), Place(right)};
        return settings.Show(places);
    }

    // 대리 객체의 필드 경로다.
    PropertyPathBuffer Path(StringView text) noexcept {
        PropertyPathBuffer path;
        TransactionHistory& history = settings.Document().History();
        CHECK(ParsePropertyPath(history.Registry(), history.Access(), settings.Targets()[0], text,
                                path));
        return path;
    }

    FieldValue Float(float value) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::Float32;
        field.float32 = value;
        return field;
    }

    CommandResult Set(StringView text, float value) noexcept {
        const FieldValue field = Float(value);
        return settings.Commands().SetProperty({.document = settings.Document().Id()},
                                               settings.Targets(), Path(text).View(), field);
    }

    const FullBodyIkGoal& Stored(usize row) noexcept {
        return Get<FullBodyIkSolverDefinition>(solver).settings.goals[row];
    }

    AssetStructEditing settings;
    ObjectHandle solver;
    Name left;
    Name right;
};

} // namespace

TEST(EditorAnimation_IkRigSettings_OneEditChangesEveryRowInOneStep) {
    SettingsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ShowBoth());
    REQUIRE(bench.settings.Targets().Size() == 2);
    const usize steps = bench.History().UndoCount();
    REQUIRE(bench.Set("properties.strengthAlpha", 0.25f).IsSuccess());
    CHECK(bench.Stored(0).strengthAlpha == 0.25f);
    CHECK(bench.Stored(1).strengthAlpha == 0.25f);
    CHECK(bench.Stored(0).goal == bench.left);
    CHECK(bench.Stored(1).goal == bench.right);
    CHECK(bench.History().UndoCount() == steps + 1);
    CHECK(!bench.settings.HasPending());

    // 에셋의 실행 취소는 다음 Flush가 대리 값에 옮긴다.
    REQUIRE(bench.Undo());
    CHECK(bench.Stored(0).strengthAlpha == 1.0f);
    CHECK(bench.settings.HasPending());
    bench.settings.Flush();
    CHECK(!bench.settings.HasPending());
    CHECK(!bench.settings.Differs(bench.settings.Targets()[0],
                                  bench.Path("properties.strengthAlpha").View()));
}

TEST(EditorAnimation_IkRigSettings_ARowIsFoundByItsNameAfterItMoves) {
    SettingsBench bench;
    REQUIRE(bench.ready);
    const AssetStructPlace place = bench.Place(bench.right);
    REQUIRE(bench.settings.Show(Span<const AssetStructPlace>(&place, 1)));
    REQUIRE(bench.Edits().DisconnectGoals(Span<const Name>(&bench.left, 1),
                                          Span<const ObjectHandle>(&bench.solver, 1)));
    REQUIRE(bench.Set("properties.pinRotation", 0.5f).IsSuccess());
    CHECK(bench.Stored(0).goal == bench.right);
    CHECK(bench.Stored(0).pinRotation == 0.5f);

    // 없어진 줄에 쓰면 에셋은 그대로다.
    REQUIRE(bench.Edits().DisconnectGoals(Span<const Name>(&bench.right, 1),
                                          Span<const ObjectHandle>(&bench.solver, 1)));
    const usize steps = bench.History().UndoCount();
    (void)bench.Set("properties.pinRotation", 0.75f);
    CHECK(bench.Get<FullBodyIkSolverDefinition>(bench.solver).settings.goals.IsEmpty());
    CHECK(bench.History().UndoCount() == steps);
    CHECK(bench.History().Depth() == 0);
}

TEST(EditorAnimation_IkRigSettings_ADragIsOneStepAndCanBeCanceled) {
    SettingsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ShowBoth());
    EditCommands& commands = bench.settings.Commands();
    CommandHeader header{.document = bench.settings.Document().Id()};
    const PropertyPathBuffer path = bench.Path("properties.strengthAlpha");
    const usize steps = bench.History().UndoCount();
    const CommandResult begun =
        commands.BeginInteractive(header, bench.settings.Targets(), path.View());
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    REQUIRE(commands.UpdateInteractive(header, bench.Float(0.5f)).IsSuccess());
    CHECK(bench.settings.HasPending());
    bench.settings.Flush();
    CHECK(bench.Stored(0).strengthAlpha == 0.5f);
    REQUIRE(commands.UpdateInteractive(header, bench.Float(0.25f)).IsSuccess());
    bench.settings.Flush();
    CHECK(bench.Stored(1).strengthAlpha == 0.25f);
    REQUIRE(commands.CommitInteractive(header, bench.Float(0.125f)).IsSuccess());
    CHECK(bench.Stored(0).strengthAlpha == 0.125f);
    CHECK(bench.Stored(1).strengthAlpha == 0.125f);
    CHECK(bench.History().UndoCount() == steps + 1);
    REQUIRE(bench.Undo());
    CHECK(bench.Stored(0).strengthAlpha == 1.0f);
    bench.settings.Flush();

    header.transactionId = 0;
    const CommandResult again =
        commands.BeginInteractive(header, bench.settings.Targets(), path.View());
    REQUIRE(again.IsSuccess());
    header.transactionId = again.transactionId;
    REQUIRE(commands.UpdateInteractive(header, bench.Float(0.5f)).IsSuccess());
    bench.settings.Flush();
    CHECK(bench.Stored(0).strengthAlpha == 0.5f);
    REQUIRE(commands.CancelInteractive(header).IsSuccess());
    CHECK(bench.Stored(0).strengthAlpha == 1.0f);
    CHECK(bench.Stored(1).strengthAlpha == 1.0f);
    CHECK(bench.History().UndoCount() == steps);
    CHECK(bench.History().Depth() == 0);
}

TEST(EditorAnimation_IkRigSettings_ResettingReturnsToTheStructDefault) {
    SettingsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ShowBoth());
    REQUIRE(bench.Set("properties.strengthAlpha", 0.25f).IsSuccess());
    const PropertyPathBuffer path = bench.Path("properties.strengthAlpha");
    CHECK(bench.settings.Differs(bench.settings.Targets()[1], path.View()));
    // 이름에는 기준이 없다.
    CHECK(
        !bench.settings.Differs(bench.settings.Targets()[1], bench.Path("properties.goal").View()));
    REQUIRE(bench.settings.Reset(bench.settings.Targets(), path.View()));
    CHECK(bench.Stored(0).strengthAlpha == 1.0f);
    CHECK(bench.Stored(1).strengthAlpha == 1.0f);
    CHECK(bench.Stored(1).goal == bench.right);
    CHECK(!bench.settings.Differs(bench.settings.Targets()[1], path.View()));
}

} // namespace rocks::editor
