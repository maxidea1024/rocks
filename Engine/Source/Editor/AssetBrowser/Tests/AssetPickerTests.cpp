#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Picker/AssetPicker.h"
#include "../Private/Views/AssetBrowserAssetRow.h"
#include "../Private/Views/AssetBrowserRowToolTip.h"
#include "../Private/Views/AssetPreviewOverlay.h"

#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetTestFixtures/ValueAssets.generated.h>
#include <AssetTestFixtures/ValueAssets.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 에셋 선택기 시험이다(Docs/Design/RocksStrata 33.13절 3): 허용 타입은 부모 사슬로 맞추고(Asset을
// 허용하면 파생 둘 다) 더 거르기가 뺀다, 검색은 이름 부분 일치, 폴더 카드 없이 모든 마운트다.
// Single·Multi 고름은 onSelected로, 확정은 onConfirmed로 알리고 처음 고름을 둔다.
using namespace rocks;

#if ROCKS_WITH_EDITOR_DATA

namespace asset_picker_tests_file {

using namespace rocks::editor_session_test;
using asset_fixture::EditableAsset;
using asset_fixture::SimpleAsset;
using editor::AssetPicker;
using editor::AssetPickerCallback;
using editor::AssetPickerConfig;
using editor::AssetPickerFilter;
using editor::AssetPickerSelectionMode;
using editor::AssetPickerViewMode;

namespace {

constexpr uint64 RockId = 3400;
constexpr uint64 StoneId = 3401;
constexpr uint64 PebbleId = 3402;
constexpr uint64 EngineRockId = 3403;

bool CreateTyped(SessionScene& scene, StringView text, TypeId type, uint64 id) noexcept {
    auto path = ParseLogicalPath(scene.allocator, text);
    auto scope = scene.session.BeginWrite();
    return path && scope && scene.session.Packages().Create(path.Value(), type, FixedId(id)) &&
           scene.session.Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
}

// 코드 포인트마다 폭 7인 시험 셰이퍼다(행 글자 — 모양은 보지 않는다).
class PickerTestShaper final : public ui::TextShaper {
public:
    explicit PickerTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            // 이어지는 byte는 앞 글자에 든다(줄임표 "…" 등).
            if ((static_cast<uint8>(plain.Data()[i]) & 0xc0u) == 0x80u && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = i + 1;
                continue;
            }

            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = 7.0f}); !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// Rock(Editable, /Game/A), Stone(Simple, /Game/A), Pebble(Editable, /Game/B/Deep), 엔진
// Rock(Editable)이다.
struct PickerScene {
    explicit PickerScene(AssetEnv& env) noexcept
        : scene(env, "asset-picker", "asset-picker-engine"),
          shaper(SharedPtr<ui::TextShaper>(
              SharedPtr<PickerTestShaper>::TryMake(env.allocator, env.allocator).Value())) {
        ready = scene.Prepare(env, nullptr) && scene.Open(env) &&
                CreateTyped(scene, "/Game/A/Rock", GeneratedType<EditableAsset>::Id(), RockId) &&
                CreateTyped(scene, "/Game/A/Stone", GeneratedType<SimpleAsset>::Id(), StoneId) &&
                CreateTyped(scene, "/Game/B/Deep/Pebble", GeneratedType<EditableAsset>::Id(),
                            PebbleId) &&
                CreateTyped(scene, "/Engine/Base/Rock", GeneratedType<EditableAsset>::Id(),
                            EngineRockId);
    }

    SharedPtr<AssetPicker> Make(AssetEnv& env, AssetPickerConfig&& config) noexcept {
        auto picker = SharedPtr<AssetPicker>::TryMake(env.allocator, env.allocator, scene.session,
                                                      &env.types, nullptr, shaper);
        if (!picker || !picker.Value()->Initialize(Move(config))) {
            return {};
        }

        return picker.Value();
    }

    SessionScene scene;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

bool Shows(const AssetPicker& picker, std::initializer_list<uint64> ids) noexcept {
    const Span<const AssetId> shown = picker.ShownAssets();
    if (shown.Size() != ids.size()) {
        return false;
    }

    usize at = 0;
    for (const uint64 id : ids) {
        if (shown[at++] != FixedId(id)) {
            return false;
        }
    }

    return true;
}

// 알림을 받은 id를 적는다.
struct PickLog {
    explicit PickLog(Allocator& allocator) noexcept : ids(allocator) {
    }

    AssetPickerCallback Callback() noexcept {
        PickLog* self = this;
        return AssetPickerCallback::CreateLambda([self](Span<const AssetId> picked) noexcept {
            ++self->calls;
            self->ids.Clear();
            CHECK(self->ids.TryAppend(picked));
        });
    }

    uint32 calls = 0;
    Array<AssetId> ids;
};

} // namespace

TEST(AssetPicker_FiltersByTypeChain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickerScene fixture(env);
    REQUIRE(fixture.ready);

    // 허용 타입이 없으면 모든 에셋(엔진 포함, 이름 순 — 같은 이름 Rock은 경로 순이라 엔진
    // 먼저)이다.
    auto all = fixture.Make(env, {});
    REQUIRE(all);
    CHECK(Shows(*all, {PebbleId, EngineRockId, RockId, StoneId}));

    // EditableAsset만.
    const TypeId editable[] = {GeneratedType<EditableAsset>::Id()};
    auto editables = fixture.Make(env, {.types = editable});
    REQUIRE(editables);
    CHECK(Shows(*editables, {PebbleId, EngineRockId, RockId}));

    // Asset(부모)을 허용하면 파생 둘 다다.
    const TypeId base[] = {GeneratedType<Asset>::Id()};
    auto assets = fixture.Make(env, {.types = base});
    REQUIRE(assets);
    CHECK(Shows(*assets, {PebbleId, EngineRockId, RockId, StoneId}));

    // 맞는 형식 칸이 없는 허용 타입은 빈 목록이다(거르지 않음이 아니다).
    const TypeId none[] = {TypeId{0x7777, 0x7}};
    auto empty = fixture.Make(env, {.types = none});
    REQUIRE(empty);
    CHECK(empty->ShownAssets().IsEmpty());

    // 더 거르기가 뺀다(엔진 Rock 빼기).
    const AssetId engineRock = FixedId(EngineRockId);
    auto filtered =
        fixture.Make(env, {.types = editable,
                           .filter = AssetPickerFilter::CreateLambda(
                               [engineRock](AssetId id) noexcept { return id != engineRock; })});
    REQUIRE(filtered);
    CHECK(Shows(*filtered, {PebbleId, RockId}));
}

// 타일 재생·정지 단추다(Docs/Design/AudioSystem 3.60.5절): 미리듣기가 있는 종류에만 보이고,
// 마우스가 위에 있으면 재생, 재생 중이면 마우스와 상관없이 정지 단추다. 누르면 그 에셋을
// toggle한다.
TEST(AssetPreviewOverlay_ShowsAndToggles) {
    AssetEnv env;
    PickerScene scene(env);
    REQUIRE(scene.ready);
    AssetId playing{};
    AssetId* out = &playing;
    editor::AssetKindRegistry kinds(env.allocator, &env.types);
    editor::AssetPreview preview;
    preview.toggle = Delegate<void(AssetId)>::CreateLambda(
        [out](AssetId id) noexcept { *out = *out == id ? AssetId{} : id; });
    preview.isPlaying =
        Delegate<bool(AssetId)>::CreateLambda([out](AssetId id) noexcept { return *out == id; });
    auto kind = kinds.Register({.type = GeneratedType<EditableAsset>::Id(),
                                .displayName = Text::FromValue("Editable"),
                                .preview = Move(preview)});
    REQUIRE(kind);
    auto picker = SharedPtr<AssetPicker>::TryMake(env.allocator, env.allocator, scene.scene.session,
                                                  &env.types, &kinds, scene.shaper);
    REQUIRE(picker);
    REQUIRE(picker.Value()->Initialize({}));
    uint64 rock = 0;
    uint64 stone = 0;
    for (const uint64 key : picker.Value()->Shown()) {
        const AssetId id = picker.Value()->AssetIdOf(key);
        rock = id == FixedId(RockId) ? key : rock;
        stone = id == FixedId(StoneId) ? key : stone;
    }

    REQUIRE(rock != 0 && stone != 0);
    auto made = SharedPtr<editor::AssetPreviewOverlay>::TryMake(env.allocator, env.allocator,
                                                                *picker.Value());
    REQUIRE(made);
    editor::AssetPreviewOverlay& overlay = *made.Value();
    REQUIRE(overlay.Initialize());
    CHECK(overlay.Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(overlay.GetVisibility() == ui::Visibility::Collapsed);
    overlay.Bind(stone);
    CHECK(overlay.GetVisibility() == ui::Visibility::Collapsed);

    overlay.Bind(rock);
    REQUIRE(overlay.GetVisibility() == ui::Visibility::Visible);
    ui::Button* play = overlay.PlayButton();
    ui::Button* stop = overlay.StopButton();
    REQUIRE(play != nullptr && stop != nullptr);
    const auto shows = [&](bool playShown, bool stopShown) noexcept {
        overlay.UpdateBoundAttributes();
        return (play->GetVisibility() == ui::Visibility::Visible) == playShown &&
               (stop->GetVisibility() == ui::Visibility::Visible) == stopShown;
    };
    CHECK(shows(false, false));
    overlay.OnMouseEnter(0);
    CHECK(shows(true, false));

    const auto press = [](ui::Button& button) noexcept {
        ui::Geometry box;
        box.size = {40, 40};
        return button.Arrange(box).IsOk() &&
               button.OnPointerEvent({ui::PointerEventType::Down, {5, 5}}).handled &&
               button.OnPointerEvent({ui::PointerEventType::Up, {5, 5}}).handled;
    };
    REQUIRE(press(*play));
    CHECK(playing == FixedId(RockId));
    CHECK(shows(false, true));
    overlay.OnMouseLeave(0);
    CHECK(shows(false, true));
    REQUIRE(press(*stop));
    CHECK(playing.IsNull());
    CHECK(shows(false, false));

    // 다른 항목으로 다시 쓰면 앞 에셋의 상태를 잇지 않는다. 종류가 빠지면 접힌다.
    playing = FixedId(RockId);
    overlay.Bind(stone);
    CHECK(overlay.GetVisibility() == ui::Visibility::Collapsed);
    overlay.Bind(rock);
    CHECK(shows(false, true));
    kind.Value().Reset();
    overlay.Bind(rock);
    CHECK(overlay.GetVisibility() == ui::Visibility::Collapsed);
}

// 저장할 변경이 있는 에셋만 별표를 단다. 저장하거나 행이 다른 항목에 다시 묶이면 사라진다.
TEST(AssetBrowserAssetRow_MarksUnsaved) {
    AssetEnv env;
    PickerScene scene(env);
    REQUIRE(scene.ready);
    SharedPtr<AssetPicker> picker = scene.Make(env, {});
    REQUIRE(picker && picker->Shown().Size() == 4);
    uint64 rock = 0;
    uint64 stone = 0;
    for (const uint64 key : picker->Shown()) {
        const AssetId id = picker->AssetIdOf(key);
        rock = id == FixedId(RockId) ? key : rock;
        stone = id == FixedId(StoneId) ? key : stone;
    }

    REQUIRE(rock != 0 && stone != 0);
    EditorPackageSet& set = scene.scene.session.Packages();
    const editor::AssetBrowserViewMode modes[] = {editor::AssetBrowserViewMode::Tiles,
                                                  editor::AssetBrowserViewMode::List};
    for (const editor::AssetBrowserViewMode mode : modes) {
        auto row = SharedPtr<editor::AssetBrowserAssetRow>::TryMake(env.allocator, env.allocator,
                                                                    *picker, mode);
        REQUIRE(row && row.Value()->Initialize());
        editor::AssetBrowserAssetRow& shown = *row.Value();
        REQUIRE(shown.Bind({.key = rock}));
        CHECK(!shown.ShowsUnsaved());
        REQUIRE(set.MarkDirty(FixedId(RockId)));
        shown.RefreshUnsaved();
        CHECK(shown.ShowsUnsaved());
        REQUIRE(shown.Bind({.key = stone}));
        CHECK(!shown.ShowsUnsaved());
        REQUIRE(shown.Bind({.key = rock}));
        CHECK(shown.ShowsUnsaved());

        auto scope = scene.scene.session.BeginWrite();
        REQUIRE(scope);
        REQUIRE(set.Save(FixedId(RockId), scope.Value().Lock(), EditorSaveOptions{}));
        shown.RefreshUnsaved();
        CHECK(!shown.ShowsUnsaved());
    }
}

// 툴팁은 이름과 형식을 보이고, 저장할 변경이 있으면 그 줄을 더한다. 모르는 키는 NotFound다.
TEST(AssetRowToolTip_ShowsAsset) {
    AssetEnv env;
    PickerScene scene(env);
    REQUIRE(scene.ready);
    SharedPtr<AssetPicker> picker = scene.Make(env, {});
    REQUIRE(picker && !picker->Shown().IsEmpty());
    uint64 rock = 0;
    for (const uint64 key : picker->Shown()) {
        rock = picker->AssetIdOf(key) == FixedId(RockId) ? key : rock;
    }

    REQUIRE(rock != 0);
    const auto make = [&]() noexcept {
        return editor::MakeAssetRowToolTip(*picker, env.allocator, *picker, rock);
    };
    auto plain = make();
    REQUIRE(plain && plain.Value()->ChildCount() == 1);
    const usize lines = plain.Value()->ChildAt(0)->ChildCount();
    // 이름, 형식, 구분선, 안내 글, 경로다.
    CHECK(lines == 5);
    REQUIRE(scene.scene.session.Packages().MarkDirty(FixedId(RockId)));
    auto unsaved = make();
    REQUIRE(unsaved && unsaved.Value()->ChildCount() == 1);
    CHECK(unsaved.Value()->ChildAt(0)->ChildCount() == lines + 1);
    CHECK(editor::MakeAssetRowToolTip(*picker, env.allocator, *picker, 1).Error() ==
          ErrorCode::NotFound);
}

// 더 거르기의 답이 바뀌면 쓰는 쪽이 다시 거르게 한다(UE RefreshAssetViewDelegates).
TEST(AssetPicker_RefreshFiltersAgain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickerScene fixture(env);
    REQUIRE(fixture.ready);
    bool hidesStone = false;
    editor::AssetPickerRefresh refresh;
    auto picker = fixture.Make(
        env, {.filter = AssetPickerFilter::CreateLambda([&hidesStone](AssetId id) noexcept {
                  return !hidesStone || id != FixedId(StoneId);
              }),
              .refresh = &refresh});
    REQUIRE(picker && refresh.IsBound());
    REQUIRE(picker->SelectAsset(FixedId(RockId)));
    hidesStone = true;
    CHECK(picker->ShownAssets().Size() == 4);
    refresh.ExecuteIfBound();
    CHECK(Shows(*picker, {PebbleId, EngineRockId, RockId}));
    Array<AssetId> ids(env.allocator);
    REQUIRE(picker->SelectedAssets(ids));
    CHECK(ids.Size() == 1 && ids[0] == FixedId(RockId));
    // 새 에셋도 이때 보인다.
    REQUIRE(CreateTyped(fixture.scene, "/Game/A/Zinc", GeneratedType<SimpleAsset>::Id(), 3404));
    refresh.ExecuteIfBound();
    CHECK(Shows(*picker, {PebbleId, EngineRockId, RockId, 3404}));
    // 선택기가 사라진 뒤에는 아무 일도 하지 않는다.
    picker.Reset();
    refresh.ExecuteIfBound();
}

// 고른 행을 끌면 고른 것을 모두, 고르지 않은 행이면 그것만 싣는다.
TEST(AssetPicker_DragsAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickerScene fixture(env);
    REQUIRE(fixture.ready);
    auto picker = fixture.Make(env, {.allowDragging = true});
    REQUIRE(picker && picker->Shown().Size() == 4);
    const auto dragged = [&picker](usize row, usize count) noexcept {
        const ui::PointerReply reply = picker->BeginAssetDrag(picker->Shown()[row], {});
        const auto* drag = ui::DragOperationCast<editor::AssetDragOperation>(reply.beginDrag.Get());
        return reply.handled && drag != nullptr && drag->Items().Size() == count
                   ? drag->Items()[count - 1]
                   : editor::AssetDragItem{};
    };
    CHECK(dragged(3, 1).asset == FixedId(StoneId));
    REQUIRE(picker->AssetView()->SetItemSelection(picker->Shown()[0], true) &&
            picker->AssetView()->SetItemSelection(picker->Shown()[2], true));
    const auto reply = picker->BeginAssetDrag(picker->Shown()[0], {});
    const auto* both = ui::DragOperationCast<editor::AssetDragOperation>(reply.beginDrag.Get());
    REQUIRE(both != nullptr && both->Items().Size() == 2);
    CHECK(both->Items()[0].path == "/Game/B/Deep/Pebble" &&
          both->Items()[0].type == GeneratedType<EditableAsset>::Id());
    CHECK(both->Items()[1].asset == FixedId(RockId));
    CHECK(dragged(3, 1).asset == FixedId(StoneId));
    // 없는 행이다.
    CHECK(!picker->BeginAssetDrag(0, {}).handled);
}

TEST(AssetPicker_SearchAndInitialSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickerScene fixture(env);
    REQUIRE(fixture.ready);

    PickLog selected(env.allocator);
    AssetPickerConfig config{.selection = AssetPickerSelectionMode::Single,
                             .view = AssetPickerViewMode::List,
                             .initialSelection = FixedId(StoneId)};
    config.onSelected = selected.Callback();
    auto picker = fixture.Make(env, Move(config));
    REQUIRE(picker);
    // 처음 고름은 알림이 아니다(코드 고름).
    Array<AssetId> ids(env.allocator);
    REQUIRE(picker->SelectedAssets(ids));
    CHECK(ids.Size() == 1 && ids[0] == FixedId(StoneId) && selected.calls == 0);

    // 검색은 이름 부분 일치(대소문자 무시)이고 보이는 고름은 남는다.
    picker->SetSearch("ro");
    CHECK(Shows(*picker, {EngineRockId, RockId}));
    ids.Clear();
    REQUIRE(picker->SelectedAssets(ids));
    CHECK(ids.IsEmpty());
    picker->SetSearch("");
    CHECK(picker->ShownAssets().Size() == 4);

    // 목록에 없는 처음 고름은 고르지 않는다.
    const TypeId editable[] = {GeneratedType<EditableAsset>::Id()};
    auto missing = fixture.Make(env, {.types = editable, .initialSelection = FixedId(StoneId)});
    REQUIRE(missing);
    ids.Clear();
    REQUIRE(missing->SelectedAssets(ids));
    CHECK(ids.IsEmpty());
    CHECK(missing->SelectAsset(FixedId(StoneId)).Error() == ErrorCode::NotFound);
}

TEST(AssetPicker_SelectsAndConfirms) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickerScene fixture(env);
    REQUIRE(fixture.ready);

    PickLog selected(env.allocator);
    PickLog confirmed(env.allocator);
    AssetPickerConfig single{.selection = AssetPickerSelectionMode::Single};
    single.onSelected = selected.Callback();
    single.onConfirmed = confirmed.Callback();
    auto picker = fixture.Make(env, Move(single));
    REQUIRE(picker);

    // 고른 것이 없으면 확정하지 않는다.
    picker->Confirm();
    CHECK(confirmed.calls == 0);

    // 사람 고름(목록 선택)은 onSelected, Single은 하나만 남는다.
    ui::ListView* view = picker->AssetView();
    REQUIRE(view != nullptr);
    const Span<const uint64> keys = picker->Shown();
    REQUIRE(keys.Size() == 4);
    REQUIRE(view->SetItemSelection(keys[2], true));
    CHECK(selected.calls >= 1 && selected.ids.Size() == 1 && selected.ids[0] == FixedId(RockId));
    REQUIRE(view->SetItemSelection(keys[3], true));
    CHECK(selected.ids.Size() == 1 && selected.ids[0] == FixedId(StoneId));
    picker->Confirm();
    CHECK(confirmed.calls == 1 && confirmed.ids.Size() == 1 &&
          confirmed.ids[0] == FixedId(StoneId));

    // Multi는 여럿을 보기 순서로 넘긴다.
    PickLog many(env.allocator);
    AssetPickerConfig multi{};
    multi.onConfirmed = many.Callback();
    auto multiple = fixture.Make(env, Move(multi));
    REQUIRE(multiple);
    const Span<const uint64> multiKeys = multiple->Shown();
    REQUIRE(multiKeys.Size() == 4);
    REQUIRE(multiple->AssetView()->SetItemSelection(multiKeys[3], true));
    REQUIRE(multiple->AssetView()->SetItemSelection(multiKeys[0], true));
    multiple->Confirm();
    CHECK(many.calls == 1 && many.ids.Size() == 2 && many.ids[0] == FixedId(PebbleId) &&
          many.ids[1] == FixedId(StoneId));
}

} // namespace asset_picker_tests_file

#endif
