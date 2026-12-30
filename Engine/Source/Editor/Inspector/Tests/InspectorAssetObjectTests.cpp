#include "InspectorTestFixture.h"

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Editors/InspectorAssetCombo.h"
#include "../Private/InspectorBuilder.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Inspector/InspectorValueEditors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/StackPanel.h>

#include <Base/InitializerList.h>

// Inspector 에셋 객체 하드 참조 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 6): 디스크 임시
// 프로젝트 세션에 EditableAsset 둘(/Game/Kit/Axle, 닫아 둔 /Game/Kit/Wheel)과 EditableLinkAsset
// 하나(/Game/Kit/Cart)를 두고 Cart의 에셋 문서(AssetEditing)를 대상으로 본다: PicksAssets, 후보
// (target은 EditableAsset만, any는 셋), AssetOfObject(대표·패키지 객체·null), OpenAssetObject(닫힌
// 패키지 열기·형 거부·모르는 id), 값 칸(고르면 패키지를 열고 대표 handle을 쓴다 — Transaction
// 하나), Use Selected·찾아가기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_asset_object_tests_file {

using asset_fixture::EditableAsset;
using asset_fixture::EditableLinkAsset;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetBrowsingProvider;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::EditCommands;
using editor::EditDocuments;
using editor::InspectorAssetChoice;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::ShellAssetBrowsing;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

namespace {

constexpr StringView TargetRow = "EditableLinkAsset/Links/target";
constexpr StringView AnyRow = "EditableLinkAsset/Links/any";
constexpr StringView BrowserPanel = "AssetBrowser";

constexpr uint64 AxleId = 7201;
constexpr uint64 WheelId = 7202;
constexpr uint64 CartId = 7203;
// 색인에 없는 에셋이다.
constexpr uint64 MissingId = 7299;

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

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        ++shows;
        shown = assets[0];
        shownCount = assets.Size();
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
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
    usize shownCount = 0;
};

// 시험 장면이다: 에셋 세션(Axle·Wheel·Cart — Wheel은 닫는다), Cart 에셋 문서, 셸 브라우저 연결.
// 소멸: 브라우저 연결 → 편집 기반 → 명령 → 문서 표 → 세션.
struct Scene {
    Scene() noexcept
        : allocator(env.allocator),
          assets(env, "inspector-asset-object", "inspector-asset-object-engine"),
          documents(env.allocator), commands(env.allocator, documents), browsing(env.allocator),
          browser(env.allocator) {
        ready = env.Ready() && assets.Prepare(env, nullptr) && assets.Open(env) &&
                assets.CreateSaved("/Game/Kit/Axle", AxleId) &&
                assets.CreateSaved("/Game/Kit/Wheel", WheelId) &&
                CreateLink("/Game/Kit/Cart", CartId) &&
                assets.session.Packages().Close(FixedId(WheelId)).IsOk() &&
                browsing.AddProvider(browser, nullptr, BrowserPanel).IsOk();
        if (!ready) {
            return;
        }

        auto made = UniquePtr<AssetEditing>::TryMake(allocator, allocator,
                                                     assets.session.Packages(), documents);
        ready = made.IsOk() && made.Value()->Start().IsOk();
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        auto opened = editing->OpenDocument(FixedId(CartId));
        ready = opened.IsOk();
        if (ready) {
            document = opened.Value();
            cart = RepresentativeOf(assets.session.Packages(), CartId);
            axle = RepresentativeOf(assets.session.Packages(), AxleId);
            ready = !cart.IsNull() && !axle.IsNull();
        }
    }

    ~Scene() {
        browsing.RemoveProvider(browser);
        editing.Reset();
    }

    bool CreateLink(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = assets.session.BeginWrite();
        return path && scope &&
               assets.session.Packages().Create(
                   path.Value(), GeneratedType<EditableLinkAsset>::Id(), FixedId(id)) &&
               assets.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                              EditorSaveOptions{});
    }

    // Cart 대표 객체를 대상으로 두고 에셋 문맥을 준다.
    bool Target(InspectorSource& source) noexcept {
        source.SetAssetContext({.assets = &assets.session, .browsing = &browsing});
        const ObjectHandle objects[] = {cart};
        return source.SetTargets({.document = document, .commands = &commands, .objects = objects})
            .IsOk();
    }

    ObjectHandle ReadReference(InspectorSource& source, StringView row) noexcept {
        FieldValue value(allocator);
        CHECK(source.Handle(source.FindKey(row)).Read(value).IsOk());
        return value.reference;
    }

    AssetEnv env;
    Allocator& allocator;
    SessionScene assets;
    EditDocuments documents;
    EditCommands commands;
    UniquePtr<AssetEditing> editing;
    ShellAssetBrowsing browsing;
    TestBrowser browser;
    AssetDocument* document = nullptr;
    ObjectHandle cart;
    ObjectHandle axle;
    bool ready = false;
};

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct CellSetup {
    CellSetup(Allocator& allocator, InspectorSource& source) noexcept : editors(allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(allocator, allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

bool Names(const Array<InspectorAssetChoice>& choices,
           std::initializer_list<StringView> names) noexcept {
    if (choices.Size() != names.size()) {
        return false;
    }

    usize at = 0;
    for (const StringView name : names) {
        if (!(choices[at].displayName.View() == name)) {
            return false;
        }

        ++at;
    }

    return true;
}

ui::StackPanel* MakeLine(Allocator& allocator, InspectorSource& source, StringView row,
                         SharedPtr<ui::Element>& holder) noexcept {
    auto element = source.MakeValueElement(Describe(source, source.FindKey(row)), allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    auto* line = ui::ElementCast<ui::StackPanel>(holder.Get());
    return line != nullptr && line->ChildCount() > BrowseChild ? line : nullptr;
}

editor::InspectorAssetMenu* MenuOf(ui::StackPanel& line) noexcept {
    auto* combo = ui::ElementCast<editor::InspectorAssetCombo>(line.ChildAt(ComboChild));
    return combo != nullptr ? combo->Menu().Get() : nullptr;
}

ui::Button* ButtonOf(ui::StackPanel& line, usize child) noexcept {
    return ui::ElementCast<ui::Button>(line.ChildAt(child));
}

void Press(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

} // namespace

// PicksAssets·후보·AssetOfObject·OpenAssetObject다.
TEST(InspectorAssetObject_Choices) {
    Scene scene;
    REQUIRE(scene.ready);
    InspectorSource source(scene.allocator);
    REQUIRE(scene.Target(source));
    const editor::FieldHandle target = source.Handle(source.FindKey(TargetRow));
    const editor::FieldHandle any = source.Handle(source.FindKey(AnyRow));
    CHECK(target.PicksAssets() && any.PicksAssets());
    CHECK(!editor::FieldHandle().PicksAssets());

    // target은 EditableAsset만(Cart 제외), any는 셋이다(이름 순).
    Array<InspectorAssetChoice> choices(scene.allocator);
    REQUIRE(target.AssetChoices(choices).IsOk());
    CHECK(Names(choices, {"Axle", "Wheel"}));
    REQUIRE(any.AssetChoices(choices).IsOk());
    CHECK(Names(choices, {"Axle", "Cart", "Wheel"}));

    // AssetOfObject: null은 null id, 대표 객체는 그 에셋, 패키지 객체는 대표가 아니다.
    bool representative = true;
    auto none = target.AssetOfObject(ObjectHandle{}, representative);
    CHECK(none.IsOk() && none.Value().IsNull() && !representative);
    auto axle = target.AssetOfObject(scene.axle, representative);
    CHECK(axle.IsOk() && axle.Value() == FixedId(AxleId) && representative);
    const EditorPackageInfo* cartInfo = scene.assets.session.Packages().Find(FixedId(CartId));
    REQUIRE(cartInfo != nullptr);
    auto package = target.AssetOfObject(cartInfo->package, representative);
    CHECK(package.IsOk() && package.Value() == FixedId(CartId) && !representative);

    // OpenAssetObject: 닫힌 Wheel을 열어 대표 handle, 형이 맞지 않으면 TypeMismatch(열지 않는다),
    // 모르는 id는 NotFound다.
    CHECK(scene.assets.session.Packages().Find(FixedId(WheelId)) == nullptr);
    auto wheel = target.OpenAssetObject(FixedId(WheelId));
    REQUIRE(wheel.IsOk());
    CHECK(wheel.Value() == RepresentativeOf(scene.assets.session.Packages(), WheelId));
    CHECK(target.OpenAssetObject(FixedId(CartId)).Error() == ErrorCode::TypeMismatch);
    CHECK(target.OpenAssetObject(FixedId(MissingId)).Error() == ErrorCode::NotFound);

    // 문맥이 없으면 고르지 않는다(ObjectChoices 칸 — 후보 없음).
    source.SetAssetContext({});
    CHECK(!source.Handle(source.FindKey(TargetRow)).PicksAssets());
    CHECK(source.Handle(source.FindKey(TargetRow)).AssetChoices(choices).Error() ==
          ErrorCode::NotReady);
}

// 값 칸: 에셋 메뉴 콤보(글 "None"), 고르면 닫힌 패키지를 열고 대표 handle을 쓴다(Transaction
// 하나 — "Edit Target"), 다시 보이기가 글을 맞춘다. Clear는 비운다. NoClear any는 Clear가 없다.
TEST(InspectorAssetObject_ValueCell) {
    Scene scene;
    REQUIRE(scene.ready);
    InspectorSource source(scene.allocator);
    REQUIRE(scene.Target(source));
    CellSetup setup(scene.allocator, source);
    REQUIRE(setup.ready);

    SharedPtr<ui::Element> cell;
    ui::StackPanel* line = MakeLine(scene.allocator, source, TargetRow, cell);
    REQUIRE(line != nullptr);
    editor::InspectorAssetMenu* menu = MenuOf(*line);
    REQUIRE(menu != nullptr);
    CHECK(menu->Label().SourcePattern() == StringView("None"));
    CHECK(menu->IsClearable() && !menu->HasValue());
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());

    const usize before = scene.editing->History().UndoCount();
    menu->Pick(FixedId(WheelId));
    CHECK(scene.editing->History().UndoCount() == before + 1);
    CHECK(scene.editing->History().NextUndoTitle() == StringView("Edit Target"));
    const ObjectHandle wheel = RepresentativeOf(scene.assets.session.Packages(), WheelId);
    REQUIRE(!wheel.IsNull());
    CHECK(scene.ReadReference(source, TargetRow) == wheel);
    source.SyncCells(nullptr);
    CHECK(menu->Label().SourcePattern() == StringView("Wheel") && menu->Read().pickable);
    CHECK(ButtonOf(*line, BrowseChild)->IsEnabled());

    // Clear는 비운다.
    menu->Clear();
    CHECK(scene.ReadReference(source, TargetRow).IsNull());

    line = MakeLine(scene.allocator, source, AnyRow, cell);
    REQUIRE(line != nullptr);
    menu = MenuOf(*line);
    REQUIRE(menu != nullptr);
    CHECK(!menu->IsClearable() && !menu->CanClear());
}

// Use Selected는 브라우저 선택 순서에서 처음 맞는 에셋을 열어 쓰고, 찾아가기는 값 객체의 에셋을
// 보인다. 맞는 것이 없으면 쓰지 않는다.
TEST(InspectorAssetObject_UseSelectedAndBrowse) {
    Scene scene;
    REQUIRE(scene.ready);
    InspectorSource source(scene.allocator);
    REQUIRE(scene.Target(source));
    CellSetup setup(scene.allocator, source);
    REQUIRE(setup.ready);

    const editor::FieldHandle target = source.Handle(source.FindKey(TargetRow));
    REQUIRE(scene.browser.Pick({CartId, AxleId}));
    auto picked = target.SelectedAsset();
    REQUIRE(picked.IsOk());
    CHECK(picked.Value() == FixedId(AxleId));
    CHECK(target.BrowseToAsset().Error() == ErrorCode::NotFound);

    SharedPtr<ui::Element> cell;
    ui::StackPanel* line = MakeLine(scene.allocator, source, TargetRow, cell);
    REQUIRE(line != nullptr && ButtonOf(*line, UseChild) != nullptr);
    Press(*ButtonOf(*line, UseChild));
    CHECK(scene.editing->History().NextUndoTitle() == StringView("Edit Target"));
    CHECK(scene.ReadReference(source, TargetRow) == scene.axle);

    REQUIRE(target.BrowseToAsset().IsOk());
    CHECK(scene.browser.shows == 1 && scene.browser.shown == FixedId(AxleId));

    // 맞는 선택이 없으면 쓰지 않는다.
    REQUIRE(scene.browser.Pick({CartId}));
    const usize before = scene.editing->History().UndoCount();
    Press(*ButtonOf(*line, UseChild));
    CHECK(scene.editing->History().UndoCount() == before);
    CHECK(scene.ReadReference(source, TargetRow) == scene.axle);
}

} // namespace inspector_asset_object_tests_file

#endif
