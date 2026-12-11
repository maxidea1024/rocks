#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Picker/AssetPicker.h"

#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetTestFixtures/ValueAssets.generated.h>
#include <AssetTestFixtures/ValueAssets.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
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
