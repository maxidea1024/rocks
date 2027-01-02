#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Slots/AnimationSlotSaveQuestion.h"
#include "AnimationEditorShellTestBench.h"
#include "AnimationSlotAssetsTestBench.h"

#include <Base/InitializerList.h>
#include <ToolElements/Dialogs/AppReturnType.h>

// 컴포지션과 그래프를 저장하기 전에 스켈레톤을 먼저 저장할지 묻는 것의
// 시험이다(Docs/Design/AnimationComposition 13.17.8절).
namespace animation_slot_save_question_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_editor_shell_test_support;
using namespace rocks::editor::animation_slot_assets_test_support;

struct QuestionBench : SlotAssetsBench {
    QuestionBench() noexcept {
        subject.SetQuestionHook(AnimationSlotSaveQuestion::QuestionHook::CreateLambda(
            [this](const Text& text, EditorQuestion::Answer&& reply) noexcept {
                ++questions;
                question = text.Clone();
                answer = Move(reply);
            }));
        window.onSave = Delegate<bool(AssetId)>::CreateLambda(
            [this](AssetId asset) noexcept { return canSave && Save(asset.value.low); });
    }

    // 스켈레톤에 슬롯을 더하고 Attack의 둘째 트랙이 쓰게 한다. 둘 다 저장하지 않는다.
    bool UseNewSlot(StringView slot) noexcept {
        return Change<Skeleton>(Asset(SkeletonId),
                                [&](Skeleton& skeleton) noexcept {
                                    return skeleton.slotGroups[0].slots.TryPushBack(N(slot)).IsOk();
                                }) &&
               Packages().MarkDirty(FixedId(SkeletonId)) && Use(slot);
    }

    bool Use(StringView slot) noexcept {
        return Modify([&](AnimationComposition& composition) noexcept {
            composition.slotTracks[1].slot = N(slot);
            return true;
        });
    }

    bool Finds(AssetId expected) noexcept {
        const auto found = FindUnsavedSlotSkeleton(env.allocator, Packages(), Asset(CompositionId),
                                                   ObjectTypeIdOf<AnimationComposition>());
        return found && found.Value() == expected;
    }

    Result<void> Ask() noexcept {
        return subject.Ask(
            *from, {},
            {.packages = &Packages(),
             .window = &window,
             .object = Asset(CompositionId),
             .type = ObjectTypeIdOf<AnimationComposition>()},
            AnimationSlotSaveQuestion::Reply::CreateLambda([this](bool goes) noexcept {
                ++replies;
                continues = goes;
            }));
    }

    void Answer(ui::AppReturnType with) noexcept {
        const EditorQuestion::Answer reply = Move(answer);
        answer = {};
        CHECK(reply.ExecuteIfBound(with));
    }

    SharedPtr<ui::Overlay> from =
        SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator).Value();
    RecordingWindow window{FixedId(CompositionId)};
    AnimationSlotSaveQuestion subject{env.allocator};
    EditorQuestion::Answer answer;
    Text question;
    int32 questions = 0;
    int32 replies = 0;
    bool continues = false;
    bool canSave = true;
};

TEST(EditorAnimation_SlotSaveQuestionFindsNewSlots) {
    QuestionBench bench;
    REQUIRE(bench.ready && bench.Finds({}));
    // 새 슬롯을 더했지만 쓰지 않는다.
    REQUIRE(bench.UseNewSlot("Legs") && bench.Use("UpperBody"));
    CHECK(bench.Finds({}));
    REQUIRE(bench.Use("Legs"));
    CHECK(bench.Finds(FixedId(SkeletonId)));
    // 스켈레톤에도 없는 슬롯은 스켈레톤을 저장해도 생기지 않는다.
    REQUIRE(bench.Use("Nothing"));
    CHECK(bench.Finds({}));
    REQUIRE(bench.Use("Legs") && bench.Save(SkeletonId));
    CHECK(bench.Finds({}));

    // 태그 없이 저장한 스켈레톤이면 저장된 슬롯을 모른다. DefaultSlot은 늘 있다.
    bench.hooks.Clear();
    REQUIRE(bench.Packages().MarkDirty(FixedId(SkeletonId)) && bench.Save(SkeletonId) &&
            bench.Finds({}));
    REQUIRE(bench.Packages().MarkDirty(FixedId(SkeletonId)));
    CHECK(bench.Finds(FixedId(SkeletonId)));
    REQUIRE(bench.Use("DefaultSlot"));
    CHECK(bench.Finds({}));
}

// 파생 컴포지션은 부모의 슬롯을 쓴다. 부모를 쓸 수 없으면 묻지 않고, 저장을 막지 않는다.
TEST(EditorAnimation_SlotSaveQuestionReadsTheParentOfAChild) {
    QuestionBench bench;
    constexpr uint64 ChildId = 0x9c1;
    REQUIRE(bench.ready && bench.MakeComposition("/Game/Attack_Child", ChildId, SkeletonId, {}));
    ObjectRegistry& registry = bench.Packages().Registry();
    const ObjectAccessContext access = bench.Packages().Access();
    const ObjectHandle child = bench.Asset(ChildId);
    REQUIRE(bench.Change<AnimationComposition>(child, [&](AnimationComposition& value) noexcept {
        return registry.SetReference(access, child, value.parent, bench.Asset(CompositionId))
            .IsOk();
    }));
    const auto find = [&]() noexcept {
        return FindUnsavedSlotSkeleton(bench.env.allocator, bench.Packages(), child,
                                       ObjectTypeIdOf<AnimationComposition>());
    };
    auto found = find();
    REQUIRE(found);
    CHECK(found.Value().IsNull());
    REQUIRE(bench.UseNewSlot("Legs"));
    found = find();
    REQUIRE(found);
    CHECK(found.Value() == FixedId(SkeletonId));

    REQUIRE(bench.Change<AnimationComposition>(child, [&](AnimationComposition& value) noexcept {
        return registry.SetReference(access, child, value.parent, child).IsOk();
    }));
    found = find();
    REQUIRE(found);
    CHECK(found.Value().IsNull());
}

TEST(EditorAnimation_SlotSaveQuestionAnswers) {
    QuestionBench bench;
    REQUIRE(bench.ready);
    // 물을 것이 없으면 바로 저장한다.
    REQUIRE(bench.Ask());
    CHECK(bench.replies == 1 && bench.continues && bench.questions == 0);

    REQUIRE(bench.UseNewSlot("Legs") && bench.Ask());
    CHECK(bench.questions == 1 && bench.replies == 1);
    CHECK(ShowsAs(bench.question, "This asset uses slots that are not in the saved file of the "
                                  "skeleton Hero. Save the skeleton first?"));
    CHECK(bench.Ask().Error() == ErrorCode::Busy && bench.replies == 1);
    bench.Answer(ui::AppReturnType::Cancel);
    CHECK(bench.replies == 2 && !bench.continues && bench.window.saves == 0);

    REQUIRE(bench.Ask());
    bench.Answer(ui::AppReturnType::No);
    CHECK(bench.replies == 3 && bench.continues && bench.window.saves == 0);

    // 스켈레톤을 저장하지 못하면 에셋도 저장하지 않는다.
    bench.canSave = false;
    REQUIRE(bench.Ask());
    bench.Answer(ui::AppReturnType::Yes);
    CHECK(bench.replies == 4 && !bench.continues && bench.window.saves == 1);
    bench.canSave = true;
    REQUIRE(bench.Ask());
    bench.Answer(ui::AppReturnType::Yes);
    CHECK(bench.replies == 5 && bench.continues && bench.window.saved == FixedId(SkeletonId));
    REQUIRE(bench.Ask());
    CHECK(bench.replies == 6 && bench.continues && bench.questions == 4);
}

// 창을 놓으면 답하지 않는다. 저장할 수 없는 창이면 묻지 않는다.
TEST(EditorAnimation_SlotSaveQuestionCancels) {
    QuestionBench bench;
    REQUIRE(bench.ready && bench.UseNewSlot("Legs") && bench.Ask() && bench.questions == 1);
    bench.subject.Cancel();
    bench.Answer(ui::AppReturnType::Yes);
    CHECK(bench.replies == 0 && bench.window.saves == 0);
    bench.window.onSave = {};
    REQUIRE(bench.Ask());
    CHECK(bench.replies == 1 && bench.continues && bench.questions == 1);
}

} // namespace animation_slot_save_question_tests_file

#endif
