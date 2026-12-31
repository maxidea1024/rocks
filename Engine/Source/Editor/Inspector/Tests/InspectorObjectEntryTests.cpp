#include "InspectorTestFixture.h"

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Editors/InspectorAssetMenu.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Inspector/InspectorValueEditors.h>
#include <Platform/File.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>

// Inspector 공개 에셋 칸 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — UE
// SObjectPropertyEntryBox): 디스크 임시 프로젝트 세션에 EditableAsset 둘(/Game/Kit/Axle, 닫아 둔
// /Game/Kit/Wheel)과 EditableLinkAsset 하나(/Game/Kit/Cart)를 두고, getter·콜백이 쥔 handle 하나를
// 칸으로 본다: 글(None·이름·Missing Asset), 고르기(닫힌 패키지 열기 → 대표 handle 콜백 한 번, 같은
// 값·열기 실패는 콜백 없음), allowClear, allowedType 거르기(선택기·붙여넣기), enabled, Refresh,
// customContent, 배치 RowUi.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_object_entry_tests_file {

using asset_fixture::EditableAsset;
using asset_fixture::EditableLinkAsset;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetBrowsingProvider;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::EditCommands;
using editor::EditDocuments;
using editor::InspectorAssetEntryArgs;
using editor::InspectorAssetEntryBox;
using editor::InspectorAssetMenu;
using editor::InspectorEntryStatus;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorObjectEntryArgs;
using editor::InspectorObjectEntryBox;
using editor::InspectorRowUi;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::ShellAssetBrowsing;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

namespace {

constexpr StringView BrowserPanel = "AssetBrowser";

constexpr uint64 AxleId = 7201;
constexpr uint64 WheelId = 7202;
constexpr uint64 CartId = 7203;
// 저장하지 않은 새 패키지다(색인에 없다 — "Missing Asset").
constexpr uint64 FreshId = 7204;
// 저장 뒤 닫고 파일을 지운 에셋이다(색인에는 있고 열기가 실패한다).
constexpr uint64 BoltId = 7205;
// 색인에 없는 에셋이다.
constexpr uint64 MissingId = 7299;

// 칸 자식 순서(위: 에셋 칸 줄, 아래: customContent)와 줄 자식 순서(콤보, Use Selected, 찾아가기)다.
constexpr usize LineChild = 0;
constexpr usize ContentChild = 1;
constexpr usize ComboChild = 0;
constexpr usize UseChild = 1;
constexpr usize BrowseChild = 2;

String& TestClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

Result<void> ReadTestClipboard(String& out) noexcept {
    out.Clear();
    return out.TryAppend(TestClipboard().View());
}

Result<void> WriteTestClipboard(StringView text) noexcept {
    return TestClipboard().TryAssign(text);
}

// 시험 브라우저다. 선택은 selected 하나이고(null이면 없음) 찾아가기를 센다.
class TestBrowser final : public AssetBrowsingProvider {
public:
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return selected.IsNull() ? Result<void>::Success() : out.TryPushBack(selected);
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        ++shows;
        shown = assets[0];
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint32 shows = 0;
    AssetId shown{};
    AssetId selected{};
};

// 시험 장면이다: 에셋 세션(Axle·Wheel·Cart — Wheel은 닫는다), Cart 에셋 문서, 셸 브라우저 연결,
// 시험 셰이퍼. 소멸: 브라우저 연결 → 편집 기반 → 명령 → 문서 표 → 세션.
struct Scene {
    Scene() noexcept
        : allocator(env.allocator),
          assets(env, "inspector-object-entry", "inspector-object-entry-engine"),
          documents(env.allocator), commands(env.allocator, documents), browsing(env.allocator) {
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
        auto madeShaper = SharedPtr<InspectorTestShaper>::TryMake(allocator, allocator);
        ready = made.IsOk() && made.Value()->Start().IsOk() && madeShaper.IsOk();
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        shaper = madeShaper.Value();
        auto opened = editing->OpenDocument(FixedId(CartId));
        ready = opened.IsOk();
        if (ready) {
            document = opened.Value();
            cart = RepresentativeOf(assets.session.Packages(), CartId);
            axle = RepresentativeOf(assets.session.Packages(), AxleId);
            ready = !cart.IsNull() && !axle.IsNull();
        }
    }

    ~Scene() noexcept {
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

    // 배치 함수가 받을 재료와 같은 모양이다(보기 셰이퍼·시험 클립보드·에셋 문맥).
    InspectorRowUi RowUi() noexcept {
        return InspectorRowUi{.shaper = shaper,
                              .platform = {.readClipboardText = &ReadTestClipboard,
                                           .writeClipboardText = &WriteTestClipboard},
                              .fontSize = editor::InspectorValueFontSize,
                              .assets = {.assets = &assets.session, .browsing = &browsing}};
    }

    AssetEnv env;
    Allocator& allocator;
    SessionScene assets;
    EditDocuments documents;
    EditCommands commands;
    UniquePtr<AssetEditing> editing;
    ShellAssetBrowsing browsing;
    TestBrowser browser;
    SharedPtr<ui::TextShaper> shaper;
    AssetDocument* document = nullptr;
    ObjectHandle cart;
    ObjectHandle axle;
    bool ready = false;
};

// 배치 주인 자리다: 값 handle 하나와 바뀜 기록.
struct Owner {
    ObjectHandle value;
    ObjectHandle last;
    uint32 changes = 0;
    bool enabled = true;

    ObjectHandle Current() noexcept {
        return value;
    }

    void Changed(ObjectHandle object) noexcept {
        ++changes;
        last = object;
        value = object;
    }

    bool Enabled() noexcept {
        return enabled;
    }

    InspectorObjectEntryArgs Args(TypeId allowedType) noexcept {
        return InspectorObjectEntryArgs{
            .allowedType = allowedType,
            .current = Delegate<ObjectHandle()>::CreateRaw(this, &Owner::Current),
            .onChanged = Delegate<void(ObjectHandle)>::CreateRaw(this, &Owner::Changed)};
    }
};

TypeId AxleType() noexcept {
    return GeneratedType<EditableAsset>::Id();
}

SharedPtr<InspectorObjectEntryBox> MakeBox(Scene& scene, InspectorObjectEntryArgs&& args) noexcept {
    auto made = InspectorObjectEntryBox::Make(scene.allocator, scene.RowUi(), Move(args));
    CHECK(made.IsOk());
    return made ? made.Value() : SharedPtr<InspectorObjectEntryBox>{};
}

ui::StackPanel* LineOf(ui::Element& box) noexcept {
    auto* line = ui::ElementCast<ui::StackPanel>(box.ChildAt(LineChild));
    return line != nullptr && line->ChildCount() > BrowseChild ? line : nullptr;
}

// 글 비교다(Label은 임시 Text라 그 안에서 비교한다).
bool LabelIs(const InspectorAssetMenu& menu, StringView expected) noexcept {
    return menu.Label().SourcePattern() == expected;
}

} // namespace

// 글: None, 에셋 이름(Refresh 뒤), 색인에 없는 에셋은 "Missing Asset"이다. 고르면 닫힌 패키지를
// 열고 대표 handle로 콜백을 한 번 부른다. 같은 값·형이 맞지 않는 에셋·모르는 id·열기 실패는 부르지
// 않는다. 편집 패키지 밖 객체(닫힌 패키지의 handle)도 "Missing Asset"이다.
TEST(InspectorObjectEntry_LabelAndPick) {
    Scene scene;
    REQUIRE(scene.ready);
    Owner owner;
    SharedPtr<InspectorObjectEntryBox> box = MakeBox(scene, owner.Args(AxleType()));
    REQUIRE(box);
    InspectorAssetMenu* menu = box->Menu().Get();
    REQUIRE(menu != nullptr);
    CHECK(LabelIs(*menu, StringView("None")));
    CHECK(menu->ToolTip().SourcePattern() == StringView("None"));
    CHECK(!menu->HasValue() && menu->IsClearable());
    CHECK(box->ChildCount() == 1u);

    // 닫힌 Wheel을 열어 대표 handle로 넘긴다(칸은 문서에 쓰지 않는다 — Transaction 없음).
    CHECK(scene.assets.session.Packages().Find(FixedId(WheelId)) == nullptr);
    const usize undo = scene.editing->History().UndoCount();
    menu->Pick(FixedId(WheelId));
    const ObjectHandle wheel = RepresentativeOf(scene.assets.session.Packages(), WheelId);
    REQUIRE(!wheel.IsNull());
    CHECK(owner.changes == 1u && owner.last == wheel);
    CHECK(scene.editing->History().UndoCount() == undo);
    REQUIRE(box->Refresh().IsOk());
    CHECK(LabelIs(*menu, StringView("Wheel")) && menu->Read().pickable);
    CHECK(menu->ToolTip().SourcePattern() == StringView("/Game/Kit/Wheel"));
    ui::StackPanel* line = LineOf(*box);
    REQUIRE(line != nullptr);
    CHECK(line->ChildAt(BrowseChild)->IsEnabled());
    // 콤보 어디서나 경로 툴팁이 뜬다(ST6d29).
    CHECK(line->ChildAt(ComboChild)->HasToolTip() && line->ChildAt(ComboChild)->MakeToolTip());

    // 같은 값이면 부르지 않는다. 형이 맞지 않는 Cart·모르는 id는 Warning만 남긴다.
    menu->Pick(FixedId(WheelId));
    menu->Pick(FixedId(CartId));
    menu->Pick(FixedId(MissingId));
    CHECK(owner.changes == 1u && owner.value == wheel);

    // 열기 실패(색인에는 있지만 파일이 없다)도 Warning만 남긴다.
    REQUIRE(scene.assets.CreateSaved("/Game/Kit/Bolt", BoltId));
    REQUIRE(scene.assets.session.Packages().Close(FixedId(BoltId)).IsOk());
    const String boltFile = scene.assets.ContentPath("Kit/Bolt.rasset");
    REQUIRE(platform::PhysicalFileSystem().Delete(boltFile.Data(), boltFile.ByteCount()));
    menu->Pick(FixedId(BoltId));
    CHECK(owner.changes == 1u && owner.value == wheel);
    CHECK(scene.assets.session.Packages().Find(FixedId(BoltId)) == nullptr);

    // Clear는 null로 부른다.
    menu->Clear();
    CHECK(owner.changes == 2u && owner.last.IsNull());

    // 저장하지 않은 새 패키지의 대표 객체는 색인에 없다 — "Missing Asset"이다.
    auto path = ParseLogicalPath(scene.allocator, "/Game/Kit/Fresh");
    REQUIRE(path);
    REQUIRE(scene.assets.session.Packages().Create(path.Value(), AxleType(), FixedId(FreshId)));
    owner.value = RepresentativeOf(scene.assets.session.Packages(), FreshId);
    REQUIRE(!owner.value.IsNull());
    CHECK(LabelIs(*menu, StringView("Missing Asset")));

    // 허용 타입 밖 값도 글은 에셋 이름이다(getter 값을 그대로 보인다).
    owner.value = scene.cart;
    CHECK(LabelIs(*menu, StringView("Cart")) && menu->Read().pickable);

    // 닫힌 패키지의 handle은 편집 패키지 밖이다 — 값은 있지만 에셋을 모른다.
    REQUIRE(scene.assets.session.Packages().Close(FixedId(WheelId)).IsOk());
    owner.value = wheel;
    CHECK(LabelIs(*menu, StringView("Missing Asset")));
    CHECK(menu->Read().missing && !menu->HasValue() && !menu->CanBrowse());
}

// allowClear 거짓이면 Clear가 없다. allowedType 밖 에셋은 선택기 후보·붙여넣기에서 빠진다(0이면
// 모든 타입). enabled 거짓이면 콤보·Use Selected가 꺼지고 찾아가기는 남는다.
TEST(InspectorObjectEntry_ClearTypeAndEnabled) {
    Scene scene;
    REQUIRE(scene.ready);
    Owner owner;
    owner.value = scene.axle;
    InspectorObjectEntryArgs args = owner.Args(AxleType());
    args.allowClear = false;
    args.enabled = Delegate<bool()>::CreateRaw(&owner, &Owner::Enabled);
    SharedPtr<InspectorObjectEntryBox> box = MakeBox(scene, Move(args));
    REQUIRE(box);
    InspectorAssetMenu& menu = *box->Menu();
    CHECK(!menu.IsClearable() && !menu.CanClear());
    menu.Clear();
    CHECK(owner.changes == 0u && owner.value == scene.axle);

    // 붙여넣기: 모든 타입 칸에서 복사한 Cart 글은 Axle 형 칸에 붙여넣을 수 없고 Axle 글은 된다.
    Owner any;
    any.value = scene.cart;
    SharedPtr<InspectorObjectEntryBox> anyBox = MakeBox(scene, any.Args(TypeId{}));
    REQUIRE(anyBox);
    REQUIRE(anyBox->Menu()->CanCopy());
    anyBox->Menu()->Copy();
    CHECK(anyBox->Menu()->CanPaste());
    CHECK(!menu.CanPaste());
    menu.Copy();
    CHECK(anyBox->Menu()->CanPaste() && menu.CanPaste());

    // 선택기 후보: 같은 값 연결이 거른다.
    editor::ShellExtensions extensions(scene.allocator);
    editor::AssetPickerConfig seen{};
    Allocator* memory = &scene.allocator;
    auto picker = extensions.RegisterAssetPicker(
        {.make = editor::AssetPickerFactory::CreateLambda(
             [memory, &seen](const editor::AssetPickerArgs&,
                             editor::AssetPickerConfig&& config) noexcept {
                 seen = Move(config);
                 auto frame = SharedPtr<ui::Frame>::TryMake(*memory, *memory);
                 if (!frame) {
                     return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
                 }

                 return Result<SharedPtr<ui::Element>>::Success(
                     SharedPtr<ui::Element>(frame.Value()));
             }),
         .lease = {}});
    REQUIRE(picker.IsOk());
    scene.browsing.SetPickerSource(
        &extensions,
        {.allocator = &scene.allocator, .assets = &scene.assets.session, .shaper = scene.shaper});
    auto browser = InspectorAssetMenu::MakeBrowser(box->Menu(), {});
    REQUIRE(browser.IsOk());
    REQUIRE(seen.filter.IsBound());
    CHECK(seen.filter.Execute(FixedId(AxleId)) && seen.filter.Execute(FixedId(WheelId)));
    CHECK(!seen.filter.Execute(FixedId(CartId)) && !seen.filter.Execute(FixedId(MissingId)));
    auto anyBrowser = InspectorAssetMenu::MakeBrowser(anyBox->Menu(), {});
    REQUIRE(anyBrowser.IsOk());
    CHECK(seen.filter.Execute(FixedId(CartId)));
    scene.browsing.SetPickerSource(nullptr, {});

    // enabled: 꺼지면 콤보·Use Selected가 꺼지고 찾아가기는 값이 있어 켜져 있다.
    ui::StackPanel* line = LineOf(*box);
    REQUIRE(line != nullptr);
    CHECK(line->ChildAt(ComboChild)->IsEnabled() && line->ChildAt(UseChild)->IsEnabled());
    owner.enabled = false;
    // Refresh 전이라 콤보가 켜져 있어도 꺼진 칸은 쓰지 않는다(켜짐은 getter다).
    menu.Pick(FixedId(WheelId));
    CHECK(owner.changes == 0u && owner.value == scene.axle);
    REQUIRE(box->Refresh().IsOk());
    CHECK(!line->ChildAt(ComboChild)->IsEnabled() && !line->ChildAt(UseChild)->IsEnabled());
    CHECK(line->ChildAt(BrowseChild)->IsEnabled() && !menu.CanPaste());
    menu.Browse();
    CHECK(scene.browser.shows == 1u && scene.browser.shown == FixedId(AxleId));
    owner.enabled = true;
    REQUIRE(box->Refresh().IsOk());
    CHECK(line->ChildAt(ComboChild)->IsEnabled());
}

// Refresh는 getter의 새 값을 보인다. customContent는 칸 아래 줄이다. 인자 규칙: current·onChanged·
// shaper가 없으면 InvalidArgument, 등록되지 않은 allowedType은 형 조회 오류.
TEST(InspectorObjectEntry_RefreshAndContent) {
    Scene scene;
    REQUIRE(scene.ready);
    Owner owner;
    InspectorObjectEntryArgs args = owner.Args(AxleType());
    auto content = SharedPtr<ui::Frame>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(content.IsOk());
    args.customContent = content.Value();
    SharedPtr<InspectorObjectEntryBox> box = MakeBox(scene, Move(args));
    REQUIRE(box);
    REQUIRE(box->ChildCount() == 2u);
    CHECK(box->ChildAt(ContentChild) == content.Value().Get());
    ui::StackPanel* line = LineOf(*box);
    REQUIRE(line != nullptr);
    CHECK(!line->ChildAt(BrowseChild)->IsEnabled());

    owner.value = scene.axle;
    REQUIRE(box->Refresh().IsOk());
    CHECK(LabelIs(*box->Menu(), StringView("Axle")));
    CHECK(line->ChildAt(BrowseChild)->IsEnabled());
    owner.value = ObjectHandle{};
    REQUIRE(box->Refresh().IsOk());
    CHECK(LabelIs(*box->Menu(), StringView("None")));
    CHECK(!line->ChildAt(BrowseChild)->IsEnabled());

    // 등록되지 않은 허용 타입은 짓지 않는다(후보가 늘 비는 칸을 조용히 만들지 않는다).
    CHECK(!InspectorObjectEntryBox::Make(scene.allocator, scene.RowUi(),
                                         owner.Args(TypeId{.high = 0x51, .low = 0x52}))
               .IsOk());

    InspectorObjectEntryArgs unbound;
    CHECK(InspectorObjectEntryBox::Make(scene.allocator, scene.RowUi(), Move(unbound)).Error() ==
          ErrorCode::InvalidArgument);
    InspectorRowUi noShaper = scene.RowUi();
    noShaper.shaper = {};
    CHECK(
        InspectorObjectEntryBox::Make(scene.allocator, noShaper, owner.Args(AxleType())).Error() ==
        ErrorCode::InvalidArgument);
}

// current로 말할 수 없는 상태: 섞인 값은 "Multiple Values", 찾을 수 없는 값은 "Missing Asset"이고,
// None이나 current와 같은 것을 골라도 부른다. Value로 돌아오면 같은 값은 부르지 않는다.
TEST(InspectorObjectEntry_Status) {
    Scene scene;
    REQUIRE(scene.ready);
    Owner owner;
    InspectorEntryStatus status = InspectorEntryStatus::Mixed;
    InspectorObjectEntryArgs args = owner.Args(AxleType());
    args.status =
        Delegate<InspectorEntryStatus()>::CreateLambda([&status]() noexcept { return status; });
    SharedPtr<InspectorObjectEntryBox> box = MakeBox(scene, Move(args));
    REQUIRE(box);
    InspectorAssetMenu& menu = *box->Menu();
    CHECK(LabelIs(menu, StringView("Multiple Values")) && !menu.HasValue());
    menu.Clear();
    CHECK(owner.changes == 1u && owner.last.IsNull());
    status = InspectorEntryStatus::Missing;
    CHECK(LabelIs(menu, StringView("Missing Asset")) && !menu.HasValue() && !menu.CanBrowse());
    menu.Clear();
    CHECK(owner.changes == 2u);
    status = InspectorEntryStatus::Value;
    CHECK(LabelIs(menu, StringView("None")));
    menu.Clear();
    CHECK(owner.changes == 2u);

    AssetId value{};
    uint32 changes = 0;
    status = InspectorEntryStatus::Mixed;
    auto made = InspectorAssetEntryBox::Make(
        scene.allocator, scene.RowUi(),
        {.allowedType = AxleType(),
         .current = Delegate<AssetId()>::CreateLambda([&value]() noexcept { return value; }),
         .onChanged =
             Delegate<void(AssetId)>::CreateLambda([&changes](AssetId) noexcept { ++changes; }),
         .status = Delegate<InspectorEntryStatus()>::CreateLambda(
             [&status]() noexcept { return status; })});
    REQUIRE(made);
    InspectorAssetMenu& ids = *made.Value()->Menu();
    CHECK(LabelIs(ids, StringView("Multiple Values")));
    ids.Clear();
    CHECK(changes == 1u);
    status = InspectorEntryStatus::Value;
    ids.Clear();
    CHECK(changes == 1u && LabelIs(ids, StringView("None")));
}

// 에셋 id 칸: 고르면 id만 주고 패키지를 열지 않는다. 같은 값, 다른 타입, 모르는 id는 부르지 않는다.
// 색인에 없는 값은 "Missing Asset"이다. 꺼지면 고칠 수 없고 찾아가기는 된다.
TEST(InspectorAssetEntry_PickAndClear) {
    Scene scene;
    REQUIRE(scene.ready);
    AssetId value{};
    uint32 changes = 0;
    bool enabled = true;
    const auto make = [&](bool allowClear) noexcept {
        return InspectorAssetEntryBox::Make(
            scene.allocator, scene.RowUi(),
            {.allowedType = AxleType(),
             .current = Delegate<AssetId()>::CreateLambda([&value]() noexcept { return value; }),
             .onChanged =
                 Delegate<void(AssetId)>::CreateLambda([&value, &changes](AssetId asset) noexcept {
                     value = asset;
                     ++changes;
                 }),
             .allowClear = allowClear,
             .enabled = Delegate<bool()>::CreateLambda([&enabled]() noexcept { return enabled; })});
    };
    auto made = make(true);
    REQUIRE(made.IsOk());
    InspectorAssetEntryBox& box = *made.Value();
    InspectorAssetMenu& menu = *box.Menu();
    CHECK(LabelIs(menu, StringView("None")) && !menu.HasValue());

    menu.Pick(FixedId(WheelId));
    CHECK(changes == 1u && value == FixedId(WheelId));
    CHECK(scene.assets.session.Packages().Find(FixedId(WheelId)) == nullptr);
    CHECK(LabelIs(menu, StringView("Wheel")) && menu.Read().pickable);
    menu.Pick(FixedId(WheelId));
    menu.Pick(FixedId(CartId));
    menu.Pick(FixedId(MissingId));
    CHECK(changes == 1u && value == FixedId(WheelId));
    menu.Copy();
    menu.Clear();
    CHECK(changes == 2u && value.IsNull());
    REQUIRE(menu.CanPaste());
    menu.Paste();
    CHECK(changes == 3u && value == FixedId(WheelId));

    enabled = false;
    menu.Clear();
    menu.Pick(FixedId(AxleId));
    CHECK(changes == 3u && value == FixedId(WheelId));
    REQUIRE(box.Refresh().IsOk());
    ui::StackPanel* line = LineOf(box);
    REQUIRE(line != nullptr);
    CHECK(!line->ChildAt(ComboChild)->IsEnabled() && !line->ChildAt(UseChild)->IsEnabled());
    CHECK(line->ChildAt(BrowseChild)->IsEnabled());
    enabled = true;

    value = FixedId(MissingId);
    CHECK(LabelIs(menu, StringView("Missing Asset")));
    auto kept = make(false);
    REQUIRE(kept.IsOk());
    CHECK(!kept.Value()->Menu()->IsClearable());
    kept.Value()->Menu()->Clear();
    CHECK(changes == 3u && value == FixedId(MissingId));

    // accepts는 타입이 맞는 에셋을 더 좁힌다. 이미 든 값은 그대로 보인다.
    value = FixedId(WheelId);
    auto narrowed = InspectorAssetEntryBox::Make(
        scene.allocator, scene.RowUi(),
        {.allowedType = AxleType(),
         .current = Delegate<AssetId()>::CreateLambda([&value]() noexcept { return value; }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda(
             [&value](AssetId asset) noexcept { value = asset; }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda(
             [](AssetId asset) noexcept { return asset == FixedId(AxleId); })});
    REQUIRE(narrowed.IsOk());
    InspectorAssetMenu& narrow = *narrowed.Value()->Menu();
    CHECK(LabelIs(narrow, StringView("Wheel")));
    narrow.Pick(FixedId(AxleId));
    CHECK(value == FixedId(AxleId));
    narrow.Pick(FixedId(WheelId));
    CHECK(value == FixedId(AxleId));

    InspectorAssetEntryArgs unbound;
    CHECK(InspectorAssetEntryBox::Make(scene.allocator, scene.RowUi(), Move(unbound)).Error() ==
          ErrorCode::InvalidArgument);
}

// 값이 비면 대신 쓰이는 에셋의 이름을 보인다. 값이 아니므로 복사하거나 찾아갈 수 없다.
TEST(InspectorAssetEntry_Fallback) {
    Scene scene;
    REQUIRE(scene.ready);
    AssetId value{};
    AssetId fallback = FixedId(AxleId);
    auto made = InspectorAssetEntryBox::Make(
        scene.allocator, scene.RowUi(),
        {.allowedType = AxleType(),
         .current = Delegate<AssetId()>::CreateLambda([&value]() noexcept { return value; }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda(
             [&value](AssetId asset) noexcept { value = asset; }),
         .fallback =
             Delegate<AssetId()>::CreateLambda([&fallback]() noexcept { return fallback; })});
    REQUIRE(made.IsOk());
    InspectorAssetMenu& menu = *made.Value()->Menu();
    CHECK(LabelIs(menu, StringView("Axle")) && menu.ShowsFallback());
    CHECK(!menu.HasValue() && !menu.CanCopy() && !menu.CanBrowse());
    // 같은 에셋이라도 고르면 값이다.
    menu.Pick(FixedId(AxleId));
    CHECK(value == FixedId(AxleId) && !menu.ShowsFallback() && menu.CanBrowse());
    menu.Clear();
    CHECK(value.IsNull() && menu.ShowsFallback());
    fallback = AssetId{};
    CHECK(LabelIs(menu, StringView("None")) && !menu.ShowsFallback());
}

// accepts가 거른 에셋은 고르거나 붙일 수 없고, 이미 정한 값은 그대로 보인다.
TEST(InspectorAssetEntry_AcceptsOnPasteAndUseSelected) {
    Scene scene;
    REQUIRE(scene.ready);
    AssetId value = FixedId(AxleId);
    uint32 changes = 0;
    AssetId allowed = FixedId(WheelId);
    auto made = InspectorAssetEntryBox::Make(
        scene.allocator, scene.RowUi(),
        {.allowedType = AxleType(),
         .current = Delegate<AssetId()>::CreateLambda([&value]() noexcept { return value; }),
         .onChanged =
             Delegate<void(AssetId)>::CreateLambda([&value, &changes](AssetId asset) noexcept {
                 value = asset;
                 ++changes;
             }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda(
             [&allowed](AssetId asset) noexcept { return asset == allowed; })});
    REQUIRE(made.IsOk());
    InspectorAssetMenu& menu = *made.Value()->Menu();
    CHECK(LabelIs(menu, StringView("Axle")));
    menu.Copy();
    menu.Pick(FixedId(WheelId));
    CHECK(changes == 1u && value == FixedId(WheelId));
    menu.Pick(FixedId(AxleId));
    menu.Paste();
    CHECK(changes == 1u && value == FixedId(WheelId));
    allowed = FixedId(AxleId);
    menu.Paste();
    CHECK(changes == 2u && value == FixedId(AxleId));

    // Use Selected도 거른 에셋은 쓰지 않는다.
    scene.browser.selected = FixedId(WheelId);
    menu.UseSelected();
    CHECK(changes == 2u);
    allowed = FixedId(WheelId);
    menu.UseSelected();
    CHECK(changes == 3u && value == FixedId(WheelId));
}

// 배치 함수의 RowUi는 보기 셰이퍼·글자 크기·에셋 문맥이다(짓기 동안 원본이 채운다).
TEST(InspectorObjectEntry_RowUiFromView) {
    Scene scene;
    REQUIRE(scene.ready);
    InspectorValueEditors editors(scene.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    InspectorRowUi seen{};
    uint32 calls = 0;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<EditableLinkAsset>::Id(),
         .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateLambda(
             [&seen, &calls](InspectorLayoutBuilder& layout) noexcept {
                 ++calls;
                 seen = layout.RowUi();
                 return Result<void>::Success();
             })}};
    InspectorSource source(scene.allocator);
    source.SetValueEditors(&editors, InspectorUiContext{.shaper = scene.shaper, .fontSize = 11.0f});
    source.SetInstanceLayouts(instances);
    source.SetAssetContext({.assets = &scene.assets.session, .browsing = &scene.browsing});
    const ObjectHandle objects[] = {scene.cart};
    REQUIRE(source
                .SetTargets(
                    {.document = scene.document, .commands = &scene.commands, .objects = objects})
                .IsOk());
    CHECK(calls == 1u);
    CHECK(seen.shaper.Get() == scene.shaper.Get() && seen.fontSize == 11.0f);
    CHECK(seen.assets.assets == &scene.assets.session && seen.assets.browsing == &scene.browsing);
}

} // namespace inspector_object_entry_tests_file

#endif
