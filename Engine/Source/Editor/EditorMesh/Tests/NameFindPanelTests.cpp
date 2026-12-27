#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/FindReplace/NameFindList.h"
#include "../Private/FindReplace/NameFindPanel.h"
#include "../Private/FindReplace/NameFindRow.h"
#include "../Private/FindReplace/NameFindTab.h"
#include "MeshImportFlowTestSupport.h"
#include "NameFindTestSupport.h"

#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>

// Find/Replace 탭의 화면 시험이다(Docs/Design/MeshEditor 17.12절 MX9h2 1–5, MX9h3 1).
namespace name_find_panel_tests_file {

using namespace name_find_test;
using editor::NameFindList;
using editor::NameFindPanel;
using editor::NameFindRow;
using editor::NameFindState;
using editor::NameFindTab;

namespace {

constexpr Vec2 PanelWindow{1400, 600};

// 도구 줄의 블록 차례다(NameFindPanel::BuildTools).
constexpr usize RefreshBlock = 2;
constexpr usize MatchCaseBlock = 4;
constexpr usize WholeWordBlock = 5;
constexpr usize MorphsBlock = 7;
constexpr usize MaterialsBlock = 8;

struct PanelBench {
    PanelBench() noexcept
        : kinds(assets.Base().allocator, &assets.Base().env.types), tokens(assets.Base().allocator),
          window(assets.Base().allocator, "Names"), app(assets.Base().allocator),
          tab(assets.Base().allocator) {
        Scene& scene = assets.Base();
        app.SetClock(clock.Function());
        root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator).Value();
        if (!assets.ready || !AddKind(ObjectTypeIdOf<SkeletalMesh>(), "Skeletal Mesh") ||
            !AddKind(ObjectTypeIdOf<Skeleton>(), "Skeleton") ||
            !AddKind(ObjectTypeIdOf<AnimationClip>(), "Animation Clip") ||
            !tab.Start({.packages = &assets.Packages(),
                        .ui = {.shaper = scene.shaper,
                               .fontSize = 13,
                               .assets = {.assets = &scene.assets.session, .kinds = &kinds}},
                        .history = &scene.bodyDoc->History(),
                        .window = &window})) {
            return;
        }

        auto content = tab.Content();
        ready = content && root->TryAddChild(content.Value()).IsOk();
        app.SetRoot(root);
        Frames();
    }

    ~PanelBench() noexcept {
        app.SetRoot({});
        tab.Release();
        app.Shutdown();
    }

    bool AddKind(TypeId type, StringView name) noexcept {
        auto token =
            kinds.Register({.type = type,
                            .displayName = Text::FromValue(name),
                            .open = editor::AssetOpener::CreateLambda([this](AssetId id) noexcept {
                                opened = id;
                                return Result<void>::Success();
                            })});
        return token && tokens.TryPushBack(Move(token.Value())).IsOk();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(PanelWindow, {}), SectionTestDpi));
        }
    }

    NameFindPanel& Panel() noexcept {
        return *tab.Panel();
    }

    NameFindState& State() noexcept {
        return *tab.State();
    }

    NameFindList& List() noexcept {
        return *Panel().List();
    }

    bool Find(StringView text) noexcept {
        State().SetWholeWord(false);
        const bool set = Panel().Find(State().Kind(), text).IsOk();
        Frames();
        return set;
    }

    // 목록이 보이는 에셋 이름을 차례로 이은 것이 expected인지다.
    bool Lists(StringView expected) noexcept {
        String text(assets.Base().allocator);
        for (uint32 index = 0; index < List().RootCount(); ++index) {
            const NameFindResult* const result = List().ItemOf(List().RootKey(index));
            if (result == nullptr || (index != 0 && !text.TryAppend(" ")) ||
                !text.TryAppend(result->Name())) {
                return false;
            }
        }

        return text.View() == expected;
    }

    bool CellShows(uint64 asset, usize column, StringView expected) noexcept {
        const NameFindRow* const row = List().FindRow(FixedId(asset));
        return row != nullptr && ShowsAs(row->Cell(column)->BoundText(), expected) &&
               TipShows(row->Cell(column), expected);
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Click(const ui::Element& element, uint8 count = 1) noexcept {
        const Vec2 at = CenterOf(element);
        for (uint8 click = 1; click <= count; ++click) {
            CHECK(app.RoutePointer({.type = ui::PointerEventType::Down,
                                    .position = at,
                                    .button = input::MouseButton::Left,
                                    .clickCount = click}));
            CHECK(app.RoutePointer({.type = ui::PointerEventType::Up,
                                    .position = at,
                                    .button = input::MouseButton::Left,
                                    .clickCount = click}));
        }

        Frames();
    }

    void Type(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(SectionTestUser,
                               input::InputEvent::Text(static_cast<uint32>(letter))));
        }

        Frames();
    }

    bool IsBlockShown(usize block) noexcept {
        const ui::Element* const element = Panel().Tools()->BlockElement(block);
        return element != nullptr && element->GetVisibility() == ui::Visibility::Visible;
    }

    NameScene assets;
    editor::AssetKindRegistry kinds;
    Array<editor::AssetKindToken> tokens;
    mesh_import_flow_test::RecordingWindow window;
    ui::ManualClock clock;
    ui::Application app;
    NameFindTab tab;
    SharedPtr<ui::Overlay> root;
    AssetId opened{};
    bool ready = false;
};

} // namespace

TEST(NameFindPanel_ShowsResults) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Lists("") &&
            ShowsAs(bench.List().Footer()->BoundText(), "0 items"));
    REQUIRE(bench.Find("smile"));
    CHECK(bench.Lists("Body BodySkeleton Wave") &&
          ShowsAs(bench.List().Footer()->BoundText(), "3 items"));
    CHECK(bench.CellShows(BodyId, editor::NameFindNameColumn, "Body") &&
          bench.CellShows(BodyId, editor::NameFindResultsColumn, "Smile_L") &&
          bench.CellShows(BodyId, editor::NameFindTypeColumn, "Skeletal Mesh") &&
          bench.CellShows(BodyId, editor::NameFindPathColumn, "/Game/Body") &&
          bench.CellShows(WaveId, editor::NameFindTypeColumn, "Animation Clip"));
}

// 탭을 열면 찾는 칸에 바로 친다. 저장하지 않은 편집은 다음 프레임에 나온다.
TEST(NameFindPanel_FocusesTheFindBox) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.app.IsFocusWithin(*bench.Panel().FindBox()));
    bench.Type("walk");
    CHECK(bench.State().Settings().find.View() == "walk" && bench.Lists("Wave"));
    REQUIRE(bench.assets.morphs.assets.Edit<AnimationClip>(
        bench.assets.wave, [&bench](AnimationClip& clip) noexcept {
            clip.source.curves[1].name = bench.assets.Base().Intern("Run");
            return true;
        }));
    bench.Frames();
    CHECK(bench.Lists(""));
}

// 제안을 누르면 그 글로 바로 찾고, 화살표로 고르는 동안에도 칸의 글로 찾는다.
TEST(NameFindPanel_FindsTheSuggestion) {
    PanelBench bench;
    REQUIRE(bench.ready);
    ui::SuggestionTextBox& box = *bench.Panel().FindBox();
    bench.Type("smile");
    CHECK(bench.Lists("Body BodySkeleton Wave"));
    REQUIRE(box.SuggestionRow(0) != nullptr && box.Suggestions().Size() == 3 &&
            box.Suggestions()[1].View() == "Smile_L");
    bench.Click(*box.SuggestionRow(1));
    CHECK(!box.IsShowingSuggestions() && box.GetText() == "Smile_L" &&
          bench.State().Settings().find.View() == "Smile_L" && bench.Lists("Body"));
    ui::SuggestionTextBox& replace = *bench.Panel().ReplaceBox();
    REQUIRE(bench.app.SetFocus(SectionTestUser, *replace.Box()));
    REQUIRE(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Down)));
    bench.Frames();
    CHECK(replace.GetText() == "Blink" && bench.State().Settings().replace.View() == "Blink");
}

// 스켈레톤 칸은 고른 것과 비운 것을 바로 보인다.
TEST(NameFindPanel_ShowsTheSkeleton) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile"));
    const auto shows = [&bench](StringView expected) noexcept {
        return FindText(bench.Panel().SkeletonBox(), expected) != nullptr;
    };
    CHECK(shows("None") && !shows("BodySkeleton"));
    bench.State().SetSkeleton(FixedId(BodySkeletonId));
    bench.Frames();
    REQUIRE(shows("BodySkeleton"));
    auto* const combo = FindPart<ui::ComboButton>(
        bench.Panel().SkeletonBox(), [](const ui::ComboButton&) noexcept { return true; });
    REQUIRE(combo != nullptr && combo->Open());
    bench.Frames();
    auto* const clear =
        FindPart<ui::MenuRow>(combo->MenuContent(), [](const ui::MenuRow& row) noexcept {
            return row.LabelText() == "Clear";
        });
    REQUIRE(clear != nullptr);
    clear->Invoke();
    CHECK(bench.State().Settings().skeleton.IsNull() && shows("None"));
}

TEST(NameFindPanel_TogglesOptions) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Panel().Tools()->BlockCount() == MaterialsBlock + 1 &&
            !bench.Panel().Tools()->IsOverflowing() && bench.Find("smile"));
    bench.Click(*bench.Panel().Tools()->BlockElement(WholeWordBlock));
    CHECK(bench.State().Settings().wholeWord && bench.Lists("BodySkeleton Wave"));
    bench.Click(*bench.Panel().Tools()->BlockElement(MorphsBlock));
    CHECK(bench.State().Settings().morphTargets && bench.Lists("Body BodySkeleton Wave") &&
          bench.CellShows(BodyId, editor::NameFindResultsColumn, "Morph targets: Smile"));
    bench.Click(*bench.Panel().Tools()->BlockElement(MatchCaseBlock));
    CHECK(bench.State().Settings().matchCase && bench.Lists(""));
    bench.Click(*bench.Panel().Tools()->BlockElement(MaterialsBlock));
    CHECK(bench.State().Settings().materials);
    bench.Click(*bench.Panel().Tools()->BlockElement(RefreshBlock));
    CHECK(!bench.State().IsStale());
}

// 종류를 바꾸면 그 종류의 글과 조건이 나오고, 커브의 선택지는 커브일 때만 있다.
TEST(NameFindPanel_ChangesKind) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile") && bench.IsBlockShown(MorphsBlock) &&
            bench.IsBlockShown(MaterialsBlock));
    REQUIRE(bench.Panel().KindCombo()->Select(static_cast<int32>(AnimationNameKind::Notify),
                                              ui::SelectionCause::Pointer));
    bench.Frames();
    CHECK(bench.State().Kind() == AnimationNameKind::Notify &&
          bench.Panel().FindBox()->GetText().IsEmpty() && bench.Lists("") &&
          !bench.IsBlockShown(MorphsBlock) && !bench.IsBlockShown(MaterialsBlock));
    REQUIRE(bench.Panel().Find(AnimationNameKind::Curve, "walk"));
    bench.Frames();
    CHECK(bench.Panel().KindCombo()->SelectedIndex() == 0 &&
          bench.Panel().FindBox()->GetText() == "walk" && bench.Lists("Wave") &&
          bench.IsBlockShown(MorphsBlock));
}

TEST(NameFindPanel_SortsAndKeepsSelection) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile"));
    const NameFindRow* const wave = bench.List().FindRow(FixedId(WaveId));
    REQUIRE(wave != nullptr);
    REQUIRE(bench.List().List()->SetItemSelection(wave->Item().key, true));
    CHECK(ShowsAs(bench.List().Footer()->BoundText(), "3 items (1 selected)"));
    bench.List().Header()->RequestSort(editor::NameFindNameColumn);
    bench.Frames();
    CHECK(bench.Lists("Wave BodySkeleton Body") &&
          bench.List().Header()->GetSortMode(editor::NameFindNameColumn) ==
              ui::ColumnSortMode::Descending);
    bench.List().Header()->RequestSort(editor::NameFindTypeColumn);
    bench.Frames();
    CHECK(bench.Lists("Wave Body BodySkeleton"));
    const auto selects = [&bench](usize expected) noexcept {
        Array<AssetId> ids(bench.assets.Base().allocator);
        return bench.List().CollectSelected(ids) && ids.Size() == expected &&
               (expected == 0 || ids[0] == FixedId(WaveId));
    };
    CHECK(selects(1));
    // 다시 찾아도 남은 에셋은 고른 채이고, 빠졌다 돌아온 것은 아니다.
    REQUIRE(bench.Find("smi"));
    CHECK(selects(1));
    REQUIRE(bench.Find("frown") && bench.Find("smile"));
    CHECK(selects(0) && ShowsAs(bench.List().Footer()->BoundText(), "3 items"));
}

TEST(NameFindPanel_OpensOnDoubleClick) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("walk") && bench.List().FindRow(FixedId(WaveId)) != nullptr);
    bench.Click(*bench.List().FindRow(FixedId(WaveId)), 2);
    CHECK(bench.opened == FixedId(WaveId));
}

TEST(NameFindPanel_ShowsReplaceProblem) {
    PanelBench bench;
    REQUIRE(bench.ready);
    ui::EditableTextBox& box = *bench.Panel().ReplaceBox()->Box();
    REQUIRE(bench.app.SetFocus(SectionTestUser, box));
    bench.Type("none");
    CHECK(bench.State().Settings().replace.View() == "none" && !box.HasError());
    bench.Click(*bench.Panel().Tools()->BlockElement(WholeWordBlock));
    CHECK(box.HasError() && ShowsAs(box.ErrorText(), "\"none\" cannot be used as a name."));
    bench.Click(*bench.Panel().Tools()->BlockElement(WholeWordBlock));
    CHECK(!box.HasError());
}

// 단추는 할 일이 있을 때만 켜진다. 바꾸는 단추는 바꿀 글도 있어야 한다.
TEST(NameFindPanel_EnablesButtons) {
    PanelBench bench;
    REQUIRE(bench.ready);
    // Remove, Remove All, Replace, Replace All의 차례다.
    const auto enabled = [&bench](bool remove, bool removeAll, bool replace,
                                  bool replaceAll) noexcept {
        NameFindPanel& panel = bench.Panel();
        return panel.Button({.remove = true})->IsEnabled() == remove &&
               panel.Button({.remove = true, .all = true})->IsEnabled() == removeAll &&
               panel.Button({})->IsEnabled() == replace &&
               panel.Button({.all = true})->IsEnabled() == replaceAll;
    };
    CHECK(enabled(false, false, false, false));
    REQUIRE(bench.Find("smile"));
    CHECK(enabled(false, true, false, false));
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.Panel().ReplaceBox()->Box()));
    bench.Type("Grin");
    CHECK(enabled(false, true, false, true));
    REQUIRE(bench.List().FindRow(FixedId(WaveId)) != nullptr);
    bench.Click(*bench.List().FindRow(FixedId(WaveId)));
    CHECK(enabled(true, true, true, true));
    // 이름이 될 수 없는 글로는 바꾸지 못한다.
    REQUIRE(bench.Panel().ReplaceBox()->SetText("None"));
    bench.Click(*bench.Panel().Tools()->BlockElement(WholeWordBlock));
    CHECK(!bench.Panel().CanRun({.all = true}) && bench.Panel().CanRun({.remove = true}));
}

// 고른 것만 바꾸는 단추와 모두 바꾸는 단추다. 목록은 다시 찾은 것을 보인다.
TEST(NameFindPanel_ReplacesFromButtons) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile") && bench.Panel().ReplaceBox()->SetText("Grin"));
    bench.Click(*bench.List().FindRow(FixedId(WaveId)));
    bench.Click(*bench.Panel().Button({}));
    CHECK(bench.Lists("Body BodySkeleton"));
    bench.Click(*bench.Panel().Button({.all = true}));
    CHECK(bench.Lists("") && bench.window.notices == 0);
    REQUIRE(bench.Find("grin"));
    CHECK(bench.Lists("Body BodySkeleton Wave"));
    bench.Click(*bench.Panel().Button({.remove = true, .all = true}));
    CHECK(bench.Lists(""));
    REQUIRE(bench.assets.morphs.assets.Undo());
    bench.Frames();
    CHECK(bench.Lists("Body BodySkeleton Wave"));
}

// 고치지 못한 것이 있으면 창에 알린다.
TEST(NameFindPanel_NotifiesFailures) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile") && bench.Panel().ReplaceBox()->SetText("Walk"));
    bench.Frames();
    bench.Click(*bench.Panel().Button({.all = true}));
    CHECK(bench.window.notices == 1 && bench.window.logLink &&
          bench.window.notice.View() == "1 name in 1 asset could not be replaced.");
    CHECK(bench.Lists("Wave"));
}

// 쓰는 곳 찾기는 이름 전체를 찾고, 커브가 움직이는 것도 함께 찾는다. 이름이 없으면 종류만 보인다.
TEST(NameFindPanel_FindsUses) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.tab.FindUses({.name = "Smile"}));
    bench.Frames();
    CHECK(bench.State().Settings().wholeWord && bench.Lists("BodySkeleton Wave"));
    REQUIRE(bench.tab.FindUses({.name = "Smile", .morphTargets = true, .materials = true}));
    bench.Frames();
    CHECK(bench.State().Settings().morphTargets && bench.State().Settings().materials &&
          bench.Lists("Body BodySkeleton Wave"));
    REQUIRE(bench.tab.FindUses({.name = "Smile"}));
    bench.Frames();
    CHECK(!bench.State().Settings().morphTargets && !bench.State().Settings().materials &&
          bench.Lists("BodySkeleton Wave"));
    REQUIRE(bench.tab.FindUses({.kind = AnimationNameKind::Notify}));
    bench.Frames();
    CHECK(bench.State().Kind() == AnimationNameKind::Notify && bench.Lists(""));
    REQUIRE(bench.tab.FindUses({.kind = AnimationNameKind::Curve}));
    bench.Frames();
    CHECK(bench.Panel().FindBox()->GetText() == "Smile" && bench.Lists("BodySkeleton Wave"));
}

// 창이 놓은 뒤에도 남은 요소가 배치되고 다시 찾지 않는다.
TEST(NameFindPanel_SurvivesRelease) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.Find("smile"));
    bench.tab.Release();
    bench.Frames();
    CHECK(bench.Lists("") &&
          bench.Panel().Find(AnimationNameKind::Curve, "walk").Error() == ErrorCode::NotReady);
    CHECK(bench.tab.Content().Error() == ErrorCode::NotReady);
}

} // namespace name_find_panel_tests_file

#endif
