#include "InspectorTestFixture.h"

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/InspectorBuilder.h"

#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

#include <initializer_list>

// Inspector 에셋 참조 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5): 디스크 임시 프로젝트
// 세션에 EditableAsset 셋(/Game/Zeta/Bolt·/Game/Alpha/Anchor·/Game/Alpha/Bolt)을 두고 시험
// provider로 브라우저 선택·보이기를 본다. 후보(표시 이름은 경로 마지막 구성 요소, 이름 순·같으면
// 경로 순, Soft 기대 형식·AllowedTypes, 문맥 없음 NotReady, 종류 오류), 값 칸(AssetId·Soft 선택지·
// 고름·쓰기, NoClear, 하위 객체 경로는 고름 없음, 대상마다 다른 값), Use Selected(브라우저 선택
// 순서의 처음 맞는 에셋)·찾아가기(값 다름·빈 값 NotFound, 브라우저 연결 없음 NotReady).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_asset_ref_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetBrowsingProvider;
using editor::InspectorAssetChoice;
using editor::InspectorAssetContext;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::ShellAssetBrowsing;
using editor_session_test::SessionScene;
using world_fixture::CommandShapeProbeComponent;

namespace {

constexpr StringView IconRow = "CommandShapeProbeComponent/Assets/icon";
constexpr StringView AnyAssetRow = "CommandShapeProbeComponent/Assets/anyAsset";
constexpr StringView KindAssetRow = "CommandShapeProbeComponent/Assets/kindAsset";
constexpr StringView PlainOnlyRow = "CommandShapeProbeComponent/Assets/plainOnly";
constexpr StringView KindRow = "CommandShapeProbeComponent/Kinds/kind";
constexpr StringView BrowserPanel = "AssetBrowser";

constexpr uint64 ZetaBoltId = 7101;
constexpr uint64 AnchorId = 7102;
constexpr uint64 AlphaBoltId = 7103;
// 색인에 없는 에셋이다(브라우저 선택에 섞는다).
constexpr uint64 MissingId = 7199;

// 참조 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기).
constexpr usize ComboChild = 0;
constexpr usize UseChild = 1;
constexpr usize BrowseChild = 2;

// 고른 것을 돌려주고 보인 id를 남기는 시험 브라우저다.
class TestBrowser final : public AssetBrowsingProvider {
public:
    explicit TestBrowser(Allocator& allocator) noexcept : selected(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryAppend(selected.View());
    }

    Result<void> ShowAsset(AssetId asset) noexcept override {
        ++shows;
        shown = asset;
        return Result<void>::Success();
    }

    bool Pick(std::initializer_list<uint64> ids) noexcept {
        selected.Clear();
        for (const uint64 id : ids) {
            if (!selected.TryPushBack(FixedId(id))) {
                return false;
            }
        }

        return true;
    }

    Array<AssetId> selected;
    uint32 shows = 0;
    AssetId shown{};
};

// 시험 장면이다: 에셋 세션(EditableAsset 셋)과 셸 브라우저 연결, Inspector World(에셋 형 등록 —
// 후보 형 조회), probe Component 둘.
struct Scene {
    Scene() noexcept
        : assets(env, "inspector-asset-ref", "inspector-asset-ref-engine"),
          browsing(fixture.allocator), browser(fixture.allocator) {
        ready = env.Ready() && fixture.Start() &&
                generated::AssetTestFixtures::RegisterModuleTypes(fixture.modules).IsOk() &&
                assets.Prepare(env, nullptr) && assets.Open(env) &&
                assets.CreateSaved("/Game/Zeta/Bolt", ZetaBoltId) &&
                assets.CreateSaved("/Game/Alpha/Anchor", AnchorId) &&
                assets.CreateSaved("/Game/Alpha/Bolt", AlphaBoltId) &&
                browsing.AddProvider(browser, nullptr, BrowserPanel).IsOk();
        if (ready) {
            first = fixture.MakeProbe<CommandShapeProbeComponent>();
            second = fixture.MakeProbe<CommandShapeProbeComponent>();
            ready = !first.IsNull() && !second.IsNull();
        }
    }

    ~Scene() {
        browsing.RemoveProvider(browser);
    }

    InspectorAssetContext Context() noexcept {
        return {.assets = &assets.session, .browsing = &browsing};
    }

    // 대상을 objects로 두고 에셋 문맥을 준다.
    bool Target(InspectorSource& source, Span<const ObjectHandle> objects) noexcept {
        source.SetAssetContext(Context());
        return source.SetTargets(fixture.Targets(objects)).IsOk();
    }

    AssetEnv env;
    SessionScene assets;
    Fixture fixture;
    ShellAssetBrowsing browsing;
    TestBrowser browser;
    ObjectHandle first;
    ObjectHandle second;
    bool ready = false;
};

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct CellSetup {
    CellSetup(Fixture& fixture, InspectorSource& source) noexcept : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

FieldValue ReadValue(InspectorSource& source, StringView row, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    CHECK(source.Handle(source.FindKey(row)).Read(value).IsOk());
    return value;
}

bool WriteAsset(InspectorSource& source, StringView row, ValueKind kind, uint64 id,
                StringView objectPath, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    value.guid = id == 0 ? Guid{} : FixedId(id).value;
    if (!value.string.TryAssign(objectPath)) {
        return false;
    }

    auto written = source.Handle(source.FindKey(row)).Set(value);
    return written.IsOk() && written.Value().IsSuccess();
}

// row 값 칸(참조 줄)이다. 칸 Element를 holder에 쥐고 줄을 돌려준다(아니면 null).
ui::HorizontalStack* MakeLine(Fixture& fixture, InspectorSource& source, StringView row,
                              SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    auto* line = ui::ElementCast<ui::HorizontalStack>(holder.Get());
    return line != nullptr && line->ChildCount() > BrowseChild ? line : nullptr;
}

ui::SearchableComboBox* PickerOf(ui::HorizontalStack& line) noexcept {
    return ui::ElementCast<ui::SearchableComboBox>(line.ChildAt(ComboChild));
}

ui::Button* ButtonOf(ui::HorizontalStack& line, usize child) noexcept {
    return ui::ElementCast<ui::Button>(line.ChildAt(child));
}

void Press(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

} // namespace

// 후보: 표시 이름은 경로 마지막 구성 요소, 이름 순(같으면 경로 순)이다. Soft<Object>·AssetId는 모든
// 에셋, Soft<CommandShapeKind>·AllowedTypes CommandShapeKindPlain은 맞는 에셋이 없다. 문맥이 없으면
// NotReady, 에셋 참조 행이 아니면 Unsupported, 빈 handle은 NotFound다.
TEST(InspectorAssetRef_Choices) {
    Scene scene;
    REQUIRE(scene.ready);
    InspectorSource source(scene.fixture.allocator);
    const ObjectHandle targets[] = {scene.first};
    REQUIRE(scene.Target(source, targets));

    Array<InspectorAssetChoice> choices(scene.fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(IconRow)).AssetChoices(choices).IsOk());
    REQUIRE(choices.Size() == 3);
    CHECK(choices[0].displayName.View() == StringView("Anchor") &&
          choices[0].asset == FixedId(AnchorId));
    CHECK(choices[1].displayName.View() == StringView("Bolt") &&
          choices[1].path.View() == StringView("/Game/Alpha/Bolt") &&
          choices[1].asset == FixedId(AlphaBoltId));
    CHECK(choices[2].displayName.View() == StringView("Bolt") &&
          choices[2].path.View() == StringView("/Game/Zeta/Bolt") &&
          choices[2].asset == FixedId(ZetaBoltId));

    REQUIRE(source.Handle(source.FindKey(AnyAssetRow)).AssetChoices(choices).IsOk());
    CHECK(choices.Size() == 3);
    REQUIRE(source.Handle(source.FindKey(KindAssetRow)).AssetChoices(choices).IsOk());
    CHECK(choices.IsEmpty());
    REQUIRE(source.Handle(source.FindKey(PlainOnlyRow)).AssetChoices(choices).IsOk());
    CHECK(choices.IsEmpty());

    CHECK(source.Handle(source.FindKey(KindRow)).AssetChoices(choices).Error() ==
          ErrorCode::Unsupported);
    CHECK(editor::FieldHandle().AssetChoices(choices).Error() == ErrorCode::NotFound);
    // World 문서의 객체 참조는 에셋을 고르지 않는다(세부 6 — 문서 기록부가 다르다).
    const editor::FieldHandle worldTarget =
        source.Handle(source.FindKey("CommandShapeProbeComponent/Links/target"));
    CHECK(worldTarget.IsValid() && !worldTarget.PicksAssets());
    CHECK(worldTarget.AssetChoices(choices).Error() == ErrorCode::Unsupported);

    // 문맥이 없으면 NotReady다.
    source.SetAssetContext({});
    CHECK(source.Handle(source.FindKey(IconRow)).AssetChoices(choices).Error() ==
          ErrorCode::NotReady);
}

// 값 칸: AssetId는 "None" + 후보이고 사용자 고름은 "Edit {Name}" 쓰기 하나(guid)다. Soft(NoClear)는
// "None"이 없고 고르면 guid + 빈 객체 경로다. 하위 객체 경로가 있으면 고름이 없고 찾아가기는
// 켜진다. 대상마다 값이 다르면 고름이 없고 찾아가기가 꺼진다.
TEST(InspectorAssetRef_ValueCell) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    InspectorSource source(allocator);
    const ObjectHandle one[] = {scene.first};
    REQUIRE(scene.Target(source, one));
    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);

    // AssetId·Soft는 에셋 칸 폭이다(UE SPropertyEditorAsset).
    CHECK(Describe(source, source.FindKey(IconRow)).valueWidth == ui::PropertyGridAssetValueWidth);
    CHECK(Describe(source, source.FindKey(AnyAssetRow)).valueWidth ==
          ui::PropertyGridAssetValueWidth);

    SharedPtr<ui::Element> cell;
    ui::HorizontalStack* line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr);
    ui::SearchableComboBox* picker = PickerOf(*line);
    REQUIRE(picker != nullptr && picker->Combo() != nullptr);
    REQUIRE(picker->OptionCount() == 4);
    CHECK(picker->OptionAt(0) == StringView("None") && picker->OptionAt(1) == StringView("Anchor"));
    CHECK(picker->Combo()->SelectedIndex() == 0);
    REQUIRE(ButtonOf(*line, BrowseChild) != nullptr);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());

    const usize before = scene.fixture.History().UndoCount();
    REQUIRE(picker->Combo()->Select(1, ui::SelectionCause::Direct).IsOk());
    CHECK(scene.fixture.History().UndoCount() == before);
    REQUIRE(picker->Combo()->Select(0, ui::SelectionCause::Direct).IsOk());
    REQUIRE(picker->Combo()->Select(1, ui::SelectionCause::Pointer).IsOk());
    CHECK(scene.fixture.History().NextUndoTitle() == StringView("Edit Icon"));
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(AnchorId).value);
    source.SyncCells(nullptr);
    CHECK(picker->Combo()->SelectedIndex() == 1);

    // Soft(NoClear): "None"이 없고 빈 값은 고름 없음, 고르면 guid + 빈 객체 경로다.
    line = MakeLine(scene.fixture, source, AnyAssetRow, cell);
    REQUIRE(line != nullptr);
    picker = PickerOf(*line);
    REQUIRE(picker != nullptr && picker->OptionCount() == 3);
    CHECK(picker->OptionAt(0) == StringView("Anchor") && picker->Combo()->SelectedIndex() == -1);
    REQUIRE(picker->Combo()->Select(2, ui::SelectionCause::Pointer).IsOk());
    FieldValue soft = ReadValue(source, AnyAssetRow, allocator);
    CHECK(soft.guid == FixedId(ZetaBoltId).value && soft.string.IsEmpty());

    // 하위 객체 경로가 있으면 고름이 없고 찾아가기는 켜진다.
    REQUIRE(WriteAsset(source, AnyAssetRow, ValueKind::SoftObjectReference, AnchorId, "Body.Part",
                       allocator));
    source.SyncCells(nullptr);
    CHECK(picker->Combo()->SelectedIndex() == -1);
    CHECK(ButtonOf(*line, BrowseChild)->IsEnabled());

    // 대상마다 값이 다르면 고름이 없고 찾아가기가 꺼진다.
    const ObjectHandle both[] = {scene.first, scene.second};
    REQUIRE(scene.Target(source, both));
    line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr);
    CHECK(PickerOf(*line)->Combo()->SelectedIndex() == -1);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());
}

// Use Selected는 브라우저 선택 순서에서 처음 맞는 에셋을 쓰고(색인에 없는 것은 건너뛴다, 맞는 것이
// 없으면 쓰지 않는다), 찾아가기는 브라우저에 값 에셋을 보이게 한다(값 다름·빈 값 NotFound, 브라우저
// 연결이 없으면 NotReady).
TEST(InspectorAssetRef_UseSelectedAndBrowse) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    InspectorSource source(allocator);
    const ObjectHandle one[] = {scene.first};
    REQUIRE(scene.Target(source, one));
    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);

    const editor::FieldHandle icon = source.Handle(source.FindKey(IconRow));
    const editor::FieldHandle kind = source.Handle(source.FindKey(KindAssetRow));
    CHECK(icon.SelectedAsset().Error() == ErrorCode::NotFound);
    CHECK(icon.BrowseToAsset().Error() == ErrorCode::NotFound);

    REQUIRE(scene.browser.Pick({MissingId, AlphaBoltId, AnchorId}));
    auto picked = icon.SelectedAsset();
    REQUIRE(picked.IsOk());
    CHECK(picked.Value() == FixedId(AlphaBoltId));
    CHECK(kind.SelectedAsset().Error() == ErrorCode::NotFound);

    SharedPtr<ui::Element> cell;
    ui::HorizontalStack* line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr && ButtonOf(*line, UseChild) != nullptr);
    Press(*ButtonOf(*line, UseChild));
    CHECK(scene.fixture.History().NextUndoTitle() == StringView("Edit Icon"));
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(AlphaBoltId).value);

    // 맞는 선택이 없으면 쓰지 않는다.
    REQUIRE(scene.browser.Pick({MissingId}));
    const usize before = scene.fixture.History().UndoCount();
    Press(*ButtonOf(*line, UseChild));
    CHECK(scene.fixture.History().UndoCount() == before);

    // 찾아가기: 값 에셋을 브라우저에 보인다(함수·단추).
    REQUIRE(icon.BrowseToAsset().IsOk());
    CHECK(scene.browser.shows == 1 && scene.browser.shown == FixedId(AlphaBoltId));
    source.SyncCells(nullptr);
    REQUIRE(ButtonOf(*line, BrowseChild)->IsEnabled());
    Press(*ButtonOf(*line, BrowseChild));
    CHECK(scene.browser.shows == 2);

    // 대상마다 값이 다르면 NotFound, 브라우저 연결이 없으면 NotReady다.
    const ObjectHandle both[] = {scene.first, scene.second};
    REQUIRE(scene.Target(source, both));
    CHECK(source.Handle(source.FindKey(IconRow)).BrowseToAsset().Error() == ErrorCode::NotFound);
    source.SetAssetContext({.assets = &scene.assets.session});
    CHECK(source.Handle(source.FindKey(IconRow)).SelectedAsset().Error() == ErrorCode::NotReady);
    CHECK(source.Handle(source.FindKey(IconRow)).BrowseToAsset().Error() == ErrorCode::NotReady);
    CHECK(source.Handle(source.FindKey(KindRow)).SelectedAsset().Error() == ErrorCode::Unsupported);
}

} // namespace inspector_asset_ref_tests_file

#endif
