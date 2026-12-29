#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Blend/AnimationBlendCommands.h"
#include "../Private/Blend/AnimationBlendWindow.h"
#include "AnimationBlendEditorTestBench.h"

#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreIcons.h>

// 블렌드 편집기 창 시험이다(Docs/Design/AnimationBlend 10.2, 10.6절).
namespace animation_blend_window_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_editor_test_support;

namespace {

constexpr StringView NotPlayable = "The blend cannot be played yet";

struct WindowBench : BlendEditorBench {
    WindowBench() noexcept {
        ready = ready && Open();
    }

    ~WindowBench() noexcept {
        if (editor) {
            editor->Release();
        }
    }

    bool Open() noexcept {
        auto made = SharedPtr<AnimationBlendWindow>::TryMake(screen.allocator, screen.allocator);
        auto set = SharedPtr<ui::CommandSet>::TryMake(screen.allocator, screen.allocator);
        const AssetEditorArgs args = EditorArgs();
        if (!made || !set || !DefineAnimationBlendCommands(*set.Value(), screen.allocator) ||
            !made.Value()->Build({.editor = &args,
                                  .extensions = &extensions,
                                  .platform = BlendWindowBench::Clipboard(),
                                  .commandSet = set.Value()})) {
            return false;
        }

        editor = made.Value();
        return root->TryAddChild(editor->Docks()) && screen.Paint() && FillBar();
    }

    // 셸이 하듯 툴바를 새로 짓는다.
    bool FillBar() noexcept {
        ui::ToolBarBuilder builder(screen.allocator, screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!editor->FillToolBar(builder)) {
            return false;
        }

        auto made = builder.MakeToolBar();
        if (!made || (bar && !root->RemoveChild(*bar)) || !root->TryAddChild(made.Value())) {
            return false;
        }

        bar = made.Value();
        return screen.Paint();
    }

    // 툴바의 칸은 상태 하나다.
    const ui::ToolBarBlock& Status() const noexcept {
        CHECK(bar->BlockCount() == 1);
        return *bar->BlockAt(0);
    }

    // 상태의 메뉴를 열고 text 줄을 찾는다.
    ui::MenuRow* StatusRow(StringView text) noexcept {
        auto* const button = ui::ElementCast<ui::ToolBarComboButton>(bar->BlockElement(0));
        if (button == nullptr || !button->Open() || !screen.Paint()) {
            return nullptr;
        }

        return BlendWindowBench::FindRow(button->MenuContent(), text);
    }

    // 표본 sample의 자리를 x로 바꾼다. 실행 취소에 남지 않는다.
    bool Place(usize sample, float x) noexcept {
        return assets.Change<AnimationBlend>(assets.Asset(BlendId),
                                             [&](AnimationBlend& blend) noexcept {
                                                 blend.samples[sample].position.x = x;
                                                 return true;
                                             }) &&
               screen.Paint();
    }

    bool RemoveSamples() noexcept {
        while (!editor->Edits().Samples().IsEmpty()) {
            if (!editor->Edits().RemoveSample("Remove", 0)) {
                return false;
            }
        }

        return screen.Paint();
    }

    // 저장 물음에 바로 참으로 답했는지다.
    bool SavesAtOnce() noexcept {
        int32 answers = 0;
        const bool asked = editor
                               ->AskBeforeSave(AssetEditorCloseReply::CreateLambda(
                                   [&answers](bool save) noexcept { answers += save ? 1 : 100; }))
                               .IsOk();
        return asked && answers == 1;
    }

    AnimationBlendGridView& View() const noexcept {
        return editor->Grid().View();
    }

    SharedPtr<AnimationBlendWindow> editor;
    SharedPtr<ui::ToolBar> bar;
};

} // namespace

TEST(EditorAnimation_BlendWindowOpensTheGridAndDetails) {
    WindowBench bench;
    REQUIRE(bench.ready);
    const ui::DockManager& docks = *bench.editor->Docks();
    CHECK(docks.IsOpen(AnimationBlendGridTab) && docks.IsOpen(AnimationBlendDetailsTab));
    CHECK(docks.IsOpen(AnimationBlendViewportTab) &&
          docks.IsTabWellHidden(AnimationBlendViewportTab));
    CHECK(docks.IsTabWellHidden(AnimationBlendGridTab));
    // 조명 설정을 맡은 모듈이 없으면 그 탭만 없다.
    CHECK(!docks.IsOpen(AnimationBlendPreviewSceneTab));
    CHECK(!docks.IsTabWellHidden(AnimationBlendDetailsTab));
    CHECK(bench.View().GetGeometry().size.x > 0.0f);
    // 미리 보기 점은 축의 가운데에서 시작한다.
    REQUIRE(bench.View().Preview());
    CHECK(Near(bench.View().Preview()->x, 300.0));
    CHECK(bench.detailsMade == 1 && bench.detailsReleased == 0 && bench.hasLayout);
    CHECK(docks.IsOpen(AnimationBlendAssetBrowserTab));

    bench.editor->Release();
    bench.editor->Release();
    CHECK(bench.detailsReleased == 1);
    CHECK(bench.screen.Paint());
}

TEST(EditorAnimation_BlendWindowToolBarShowsTheState) {
    WindowBench bench;
    REQUIRE(bench.ready);
    CHECK(ShowsAs(bench.Status().label, "Ready"));
    CHECK(bench.Status().icon == ui::icons::Success &&
          bench.Status().overlayIcon == ui::icons::Success);
    // 바뀐 것이 없으면 다시 짓지 않는다.
    REQUIRE(bench.screen.Paint());
    CHECK(bench.window.rebuilds == 0);
    // 상태가 그대로인 편집이다.
    REQUIRE(bench.Place(1, 400.0f));
    CHECK(bench.window.rebuilds == 0);

    // 표본 둘이 한 자리에 있다.
    REQUIRE(bench.Place(1, 0.0f));
    CHECK(bench.window.rebuilds == 1);
    REQUIRE(bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "1 Issue"));
    CHECK(bench.Status().icon == ui::icons::Error);
    const AnimationBlendStatus broken{.state = AnimationBlendState::HasIssues, .issues = 1};
    CHECK(bench.editor->Status() == broken);
    REQUIRE(bench.screen.Paint());
    CHECK(bench.window.rebuilds == 1);

    REQUIRE(bench.RemoveSamples());
    CHECK(bench.window.rebuilds >= 2);
    REQUIRE(bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "Empty"));
    CHECK(bench.Status().icon == ui::icons::Warning);
}

// 다음 프레임 전에 저장해도 툴바가 새 상태를 따라간다.
TEST(EditorAnimation_BlendWindowToolBarFollowsAfterSave) {
    WindowBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                [](AnimationBlend& blend) noexcept {
                                                    blend.samples[1].position.x = 0.0f;
                                                    return true;
                                                }));
    CHECK(bench.SavesAtOnce() && bench.window.rebuilds == 0);
    REQUIRE(bench.screen.Paint());
    CHECK(bench.window.rebuilds == 1);
}

// 상태 메뉴의 문제를 누르면 그 표본을 고른다. 표본의 문제가 아니면 Asset Details를 보인다.
TEST(EditorAnimation_BlendWindowIssuesLeadToTheirSample) {
    WindowBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.StatusRow("The blend can be played.") != nullptr);

    REQUIRE(bench.Place(1, 0.0f));
    REQUIRE(bench.FillBar());
    const Span<const AnimationBlendDiagnostic> issues = bench.editor->Edits().Issues();
    REQUIRE(issues.Size() == 1 && issues[0].issue == AnimationBlendIssue::DuplicatePosition);
    CHECK(!bench.View().Selected());
    auto* const button = ui::ElementCast<ui::ToolBarComboButton>(bench.bar->BlockElement(0));
    REQUIRE(button != nullptr && button->Open());
    auto* const panel = button->MenuContent();
    REQUIRE(panel != nullptr && panel->ChildCount() == 1);
    // 한 줄뿐이라 글을 옮겨 적지 않는다.
    ui::MenuRow* const row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(0));
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(bench.View().Selected() == Optional<uint32>(1u));

    REQUIRE(bench.Place(1, 300.0f));
    REQUIRE(bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                [](AnimationBlend& blend) noexcept {
                                                    blend.weightSpeed = -1.0f;
                                                    return true;
                                                }));
    REQUIRE(bench.FillBar());
    REQUIRE(bench.editor->Docks()->CloseTab(AnimationBlendDetailsTab));
    auto* const next = ui::ElementCast<ui::ToolBarComboButton>(bench.bar->BlockElement(0));
    REQUIRE(next != nullptr && next->Open());
    ui::MenuRow* const detail = ui::ElementCast<ui::MenuRow>(next->MenuContent()->ChildAt(0));
    REQUIRE(detail != nullptr);
    detail->Invoke();
    CHECK(bench.editor->Docks()->IsOpen(AnimationBlendDetailsTab));
    CHECK(bench.View().Selected() == Optional<uint32>(1u));
}

// 재생할 수 없는 블렌드도 저장한다. 까닭을 알린다.
TEST(EditorAnimation_BlendWindowSaveTellsWhatIsWrong) {
    WindowBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.SavesAtOnce() && bench.window.notices == 0);

    REQUIRE(bench.Place(1, 0.0f));
    CHECK(bench.SavesAtOnce() && bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, NotPlayable) && !bench.window.detail.IsEmpty());
    CHECK(bench.window.state == ui::NotificationCompletionState::None);

    REQUIRE(bench.RemoveSamples());
    CHECK(bench.SavesAtOnce() && bench.window.notices == 2);
    CHECK(ShowsAs(bench.window.notice, NotPlayable));

    // 놓은 창은 답하지 않는다.
    bench.editor->Release();
    CHECK(!bench.SavesAtOnce());
}

// 격자의 메뉴로 클립을 열거나 찾는다. 하지 못하면 알린다.
TEST(EditorAnimation_BlendWindowOpensAndBrowsesClips) {
    WindowBench bench;
    REQUIRE(bench.ready);
    const auto invoke = [&bench](StringView text) noexcept {
        bench.View().Select(Optional<uint32>(1u));
        const AnimationBlendGridView& view = bench.View();
        const Vec2 at = view.GetGeometry().render.Apply(
            view.Transform().ToLocal({300.0, 0.0}, view.Transform().Area()));
        if (!bench.screen.Click(at, input::MouseButton::Right) || !view.Menu()->IsOpen() ||
            !bench.screen.Paint()) {
            return false;
        }

        ui::MenuRow* const row = BlendWindowBench::FindRow(view.Menu()->MenuContent(), text);
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        view.Menu()->Close();
        return bench.screen.Paint();
    };

    // 툴바와 알림이 격자를 덮지 않게 뺀다.
    REQUIRE(bench.root->RemoveChild(*bench.bar));
    REQUIRE(bench.root->RemoveChild(*bench.list));
    bench.bar.Reset();
    REQUIRE(bench.screen.Paint());

    CHECK(invoke("Browse to Asset"));
    CHECK(bench.browser.shown == FixedId(RunId) && bench.window.notices == 0);
    bench.browser.result = ErrorCode::NotFound;
    CHECK(invoke("Browse to Asset"));
    CHECK(bench.window.notices == 1 && bench.window.state == ui::NotificationCompletionState::Fail);

    // 클립의 편집기가 없다.
    CHECK(invoke("Open Asset"));
    CHECK(bench.window.notices == 2);
    CHECK(ShowsAs(bench.window.notice, "The animation clip could not be opened"));
}

// Asset Browser 탭은 놓을 수 있는 클립만 보이고, 밖으로 끌 수 있다. 두 번 누르면 연다.
TEST(EditorAnimation_BlendWindowListsUsableClips) {
    WindowBench bench;
    REQUIRE(bench.ready && bench.pickers == 1 && !bench.picksSkeleton);
    const AssetPickerConfig& config = bench.picked;
    CHECK(config.allowDragging && !config.focusSearch && config.view == AssetPickerViewMode::List);
    CHECK(config.selection == AssetPickerSelectionMode::Multi);
    REQUIRE(bench.assets.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId));
    CHECK(config.filter.Execute(FixedId(JogId)) && !config.filter.Execute(FixedId(ExtraId)));

    // 에셋이 늘거나 표본의 가산 종류가 바뀌면 다시 거른다. 다른 편집에는 그대로다.
    REQUIRE(bench.screen.Paint());
    const int32 refreshes = bench.pickerRefreshes;
    CHECK(refreshes >= 1);
    REQUIRE(bench.Place(1, 400.0f));
    CHECK(bench.pickerRefreshes == refreshes);
    REQUIRE(bench.RemoveSamples());
    CHECK(bench.pickerRefreshes > refreshes);

    // 클립의 편집기가 없어 알린다.
    const AssetId clips[] = {FixedId(JogId)};
    config.onConfirmed.Execute(clips);
    CHECK(bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "The animation clip could not be opened"));

    // 놓은 창은 아무것도 보이지 않는다.
    bench.editor->Release();
    CHECK(!config.filter.Execute(FixedId(JogId)));
}

TEST(EditorAnimation_BlendStatusSummary) {
    const AnimationBlendDiagnostic empty[] = {{.issue = AnimationBlendIssue::NoSamples}};
    const AnimationBlendDiagnostic broken[] = {{.issue = AnimationBlendIssue::NoSamples},
                                               {.issue = AnimationBlendIssue::MissingSkeleton}};
    CHECK(SummarizeAnimationBlend({}, 2) == AnimationBlendStatus{});
    // 읽지 못한 에셋이다.
    CHECK(SummarizeAnimationBlend({}, 0).state == AnimationBlendState::Empty);
    CHECK(SummarizeAnimationBlend(empty, 0).state == AnimationBlendState::Empty);
    const AnimationBlendStatus both = SummarizeAnimationBlend(broken, 0);
    CHECK(both.state == AnimationBlendState::HasIssues && both.issues == 2);
}

// 문제에서 표본을 찾는다. 클립의 문제는 그 클립을 쓰는 첫 표본이다.
TEST(EditorAnimation_BlendEditsIssueSample) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const auto sampleOf = [&bench](AnimationBlendIssue issue, uint32 index) noexcept {
        return bench.edits.IssueSample({.issue = issue, .index = index});
    };
    CHECK(sampleOf(AnimationBlendIssue::SampleRate, 1) == Optional<uint32>(1u));
    CHECK(!sampleOf(AnimationBlendIssue::SampleRate, 2));
    CHECK(sampleOf(AnimationBlendIssue::ClipSkeleton, 1) == Optional<uint32>(1u));
    CHECK(!sampleOf(AnimationBlendIssue::ClipSkeleton, 5));
    CHECK(!sampleOf(AnimationBlendIssue::AxisRange, 0));
    CHECK(!sampleOf(AnimationBlendIssue::NoSamples, AnimationBlendNoIndex));
}

} // namespace animation_blend_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
