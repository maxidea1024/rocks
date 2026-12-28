#include "InspectorTestFixture.h"

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Editors/InspectorAssetCombo.h"
#include "../Private/Editors/InspectorAssetLine.h"
#include "../Private/InspectorBuilder.h"

#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Inspector/InspectorAssetReferenceCell.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

// Inspector 에셋 참조 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5): 디스크 임시 프로젝트
// 세션에 EditableAsset 셋(/Game/Zeta/Bolt·/Game/Alpha/Anchor·/Game/Alpha/Bolt)을 두고 시험
// provider로 브라우저 선택·보이기를 본다. 후보(표시 이름은 경로 마지막 구성 요소, 이름 순·같으면
// 경로 순, Soft 기대 형식·AllowedTypes, 문맥 없음 NotReady, 종류 오류), 값 칸(AssetId·Soft 선택지·
// 고름·쓰기, NoClear, 하위 객체 경로는 고름 없음, 대상마다 다른 값), Use Selected(브라우저 선택
// 순서의 처음 맞는 에셋)·찾아가기(값 다름·빈 값 NotFound, 브라우저 연결 없음 NotReady), 에셋 칸
// 메뉴 (33.13절 5 — AcceptsAsset·참조 글 Copy·Paste 두 형식·허용 밖 거절·Edit·Browse 선택기 설정).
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
constexpr StringView LinkRow = "CommandShapeProbeComponent/Asset Link/link";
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

// 시험 클립보드다(ui::Platform 함수 포인터 — 파일 범위 상태).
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

// 값 칸을 만드는 등록부와 시험 셰이퍼다(클립보드는 시험 클립보드).
struct CellSetup {
    CellSetup(Fixture& fixture, InspectorSource& source) noexcept : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(
                &editors,
                InspectorUiContext{.shaper = made.Value(),
                                   .platform = {.readClipboardText = &ReadTestClipboard,
                                                .writeClipboardText = &WriteTestClipboard}});
            shaper = made.Value();
        }
    }

    InspectorValueEditors editors;
    SharedPtr<ui::TextShaper> shaper;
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
ui::StackPanel* MakeLine(Fixture& fixture, InspectorSource& source, StringView row,
                         SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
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

// items를 끄는 끌기 사건이다.
ui::DragEvent DragOf(Fixture& fixture, const SharedPtr<ui::TextShaper>& shaper,
                     std::initializer_list<editor::AssetDragItem> items) noexcept {
    ui::DragEvent event{};
    auto operation = SharedPtr<editor::AssetDragOperation>::TryMake(fixture.allocator,
                                                                    fixture.allocator, shaper);
    CHECK(operation.IsOk() &&
          operation.Value()
              ->Initialize(Span<const editor::AssetDragItem>(items.begin(), items.size()),
                           Text::FromValue(items.begin()->path))
              .IsOk());
    if (operation) {
        event.operation = SharedPtr<ui::DragOperation>(operation.Value());
    }

    return event;
}

// link struct의 에셋 칸이다(EditableAsset만).
Result<editor::InspectorValueCell> MakeLinkCell(const editor::InspectorValueArgs& args) noexcept {
    return editor::MakeAssetReferenceCell(
        args, {.assetMember = "asset",
               .classMember = "typeName",
               .allowedType = GeneratedType<asset_fixture::EditableAsset>::Id()});
}

// 맞는 에셋이 없는 형식의 link 칸이다.
Result<editor::InspectorValueCell>
MakeClosedLinkCell(const editor::InspectorValueArgs& args) noexcept {
    return editor::MakeAssetReferenceCell(
        args, {.assetMember = "asset",
               .classMember = "typeName",
               .allowedType = GeneratedType<asset_fixture::EditableLinkAsset>::Id()});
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

// 값 칸: 메뉴 콤보 글은 에셋 이름("None")이고 고름은 "Edit {Name}" 쓰기 하나(guid)다. Clear는
// 비운다. Soft(NoClear)는 Clear가 없고 고르면 guid + 빈 객체 경로다. 하위 객체 경로가 있으면 고름
// 없음이고 찾아가기는 켜진다. 대상마다 값이 다르면 "Multiple Values"이고 찾아가기가 꺼진다.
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
    ui::StackPanel* line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr);
    editor::InspectorAssetMenu* menu = MenuOf(*line);
    REQUIRE(menu != nullptr);
    CHECK(menu->Label().SourcePattern() == StringView("None"));
    CHECK(menu->IsClearable() && menu->CanClear() && !menu->HasValue() && !menu->CanCopy());
    REQUIRE(ButtonOf(*line, BrowseChild) != nullptr);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());

    menu->Pick(FixedId(AnchorId));
    CHECK(scene.fixture.History().NextUndoTitle() == StringView("Edit Icon"));
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(AnchorId).value);
    source.SyncCells(nullptr);
    CHECK(menu->Label().SourcePattern() == StringView("Anchor") && menu->HasValue());
    CHECK(ButtonOf(*line, BrowseChild)->IsEnabled());

    // 칸보다 긴 이름은 가운데를 줄인다. 넓어지면 그대로 보인다.
    auto* combo = ui::ElementCast<editor::InspectorAssetCombo>(line->ChildAt(ComboChild));
    REQUIRE(combo != nullptr);
    const auto* name = ui::ElementCast<ui::TextLabel>(combo->ChildAt(0));
    REQUIRE(name != nullptr && name->GetText() == "Anchor");
    REQUIRE(line->Prepass(1.0f));
    const Vec2 desired = line->GetDesiredSize();
    const float hidden = name->GetDesiredSize().x * 0.5f;
    REQUIRE(line->Arrange(ui::Geometry::Root({desired.x - hidden, desired.y}, {})));
    CHECK(name->IsElided() && name->IsTruncated());
    REQUIRE(line->Arrange(ui::Geometry::Root(desired, {})));
    CHECK(!name->IsElided());
    menu->Clear();
    CHECK(ReadValue(source, IconRow, allocator).guid == Guid{});

    // Soft(NoClear): Clear가 없고 고르면 guid + 빈 객체 경로다.
    line = MakeLine(scene.fixture, source, AnyAssetRow, cell);
    REQUIRE(line != nullptr);
    menu = MenuOf(*line);
    REQUIRE(menu != nullptr);
    CHECK(!menu->IsClearable() && !menu->CanClear());
    menu->Pick(FixedId(ZetaBoltId));
    FieldValue soft = ReadValue(source, AnyAssetRow, allocator);
    CHECK(soft.guid == FixedId(ZetaBoltId).value && soft.string.IsEmpty());

    // 하위 객체 경로가 있으면 고름 없음이고 찾아가기는 켜진다.
    REQUIRE(WriteAsset(source, AnyAssetRow, ValueKind::SoftObjectReference, AnchorId, "Body.Part",
                       allocator));
    source.SyncCells(nullptr);
    CHECK(!menu->Read().pickable && menu->Read().same);
    CHECK(ButtonOf(*line, BrowseChild)->IsEnabled());

    // 대상마다 값이 다르면 "Multiple Values"이고 찾아가기가 꺼진다.
    REQUIRE(WriteAsset(source, IconRow, ValueKind::AssetId, AnchorId, {}, allocator));
    const ObjectHandle both[] = {scene.first, scene.second};
    REQUIRE(scene.Target(source, both));
    line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr && MenuOf(*line) != nullptr);
    CHECK(MenuOf(*line)->Label().SourcePattern() == StringView("Multiple Values"));
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());
}

// 에셋 칸 메뉴(33.13절 5): AcceptsAsset은 AssetChoices 조건을 에셋 하나에 본다(색인에 없으면
// 거짓). Copy는 `<도구 이름>'<경로>'`를 클립보드에 쓰고 Paste는 그 글과 경로만 둘 다 받는다(못
// 찾거나 허용 밖이면 쓰지 않는다). Edit는 종류 등록부가 있을 때 값 에셋을 연다. Browse 선택기는
// List·Single·처음 고름·AcceptsAsset 거르기이고 고르면 값을 쓰고 메뉴를 닫는다.
TEST(InspectorAssetRef_Menu) {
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
    auto accepted = icon.AcceptsAsset(FixedId(AnchorId));
    REQUIRE(accepted.IsOk());
    CHECK(accepted.Value());
    accepted = icon.AcceptsAsset(FixedId(MissingId));
    REQUIRE(accepted.IsOk());
    CHECK(!accepted.Value());
    accepted = kind.AcceptsAsset(FixedId(AnchorId));
    REQUIRE(accepted.IsOk());
    CHECK(!accepted.Value());
    CHECK(source.Handle(source.FindKey(KindRow)).AcceptsAsset(FixedId(AnchorId)).Error() ==
          ErrorCode::Unsupported);

    // 참조 글과 풀기.
    String reference(allocator);
    CHECK(icon.AssetReference(reference).Error() == ErrorCode::NotFound);
    REQUIRE(WriteAsset(source, IconRow, ValueKind::AssetId, AnchorId, {}, allocator));
    REQUIRE(icon.AssetReference(reference).IsOk());
    CHECK(reference.View() == StringView("EditableAsset'/Game/Alpha/Anchor'"));
    auto parsed = icon.ParseAsset(" /Game/Alpha/Bolt ");
    REQUIRE(parsed.IsOk());
    CHECK(parsed.Value() == FixedId(AlphaBoltId));
    parsed = icon.ParseAsset("Anything'/Game/Zeta/Bolt'");
    REQUIRE(parsed.IsOk());
    CHECK(parsed.Value() == FixedId(ZetaBoltId));
    CHECK(icon.ParseAsset("/Game/Alpha/Nope").Error() == ErrorCode::NotFound);
    CHECK(icon.ParseAsset("Tool'/Game/Alpha/Anchor").Error() == ErrorCode::InvalidArgument);
    CHECK(kind.ParseAsset("/Game/Alpha/Anchor").Error() == ErrorCode::TypeMismatch);

    // Copy → Clear → Paste가 값을 되돌린다. 해석되지 않는 클립보드는 Paste가 꺼지고 쓰지 않는다.
    SharedPtr<ui::Element> cell;
    ui::StackPanel* line = MakeLine(scene.fixture, source, IconRow, cell);
    REQUIRE(line != nullptr && MenuOf(*line) != nullptr);
    editor::InspectorAssetMenu& menu = *MenuOf(*line);
    REQUIRE(menu.CanCopy());
    menu.Copy();
    CHECK(TestClipboard().View() == StringView("EditableAsset'/Game/Alpha/Anchor'"));
    menu.Clear();
    CHECK(ReadValue(source, IconRow, allocator).guid == Guid{});
    REQUIRE(menu.CanPaste());
    menu.Paste();
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(AnchorId).value);
    REQUIRE(WriteTestClipboard("/Game/Alpha/Nope").IsOk());
    CHECK(!menu.CanPaste());
    const usize before = scene.fixture.History().UndoCount();
    menu.Paste();
    CHECK(scene.fixture.History().UndoCount() == before);

    // 행 붙여넣기도 받는 형식을 검사한다: plainOnly는 EditableAsset을 받지 않으므로
    // 복사한 Anchor 값이 쓰이지 않는다.
    source.SetPlatform(
        {.readClipboardText = &ReadTestClipboard, .writeClipboardText = &WriteTestClipboard});
    source.OnCopy(source.FindKey(IconRow));
    REQUIRE(!TestClipboard().View().IsEmpty());
    const FieldValue plainBefore = ReadValue(source, PlainOnlyRow, allocator);
    source.OnPaste(source.FindKey(PlainOnlyRow));
    CHECK(ReadValue(source, PlainOnlyRow, allocator).guid == plainBefore.guid);
    CHECK(scene.fixture.History().UndoCount() == before);

    // Edit: 종류 등록부가 없으면 꺼지고 NotReady, 있으면 값 에셋을 연다.
    CHECK(!menu.CanEdit() && icon.EditAsset().Error() == ErrorCode::NotReady);
    editor::AssetKindRegistry kinds(allocator);
    AssetId opened{};
    auto token =
        kinds.Register({.type = GeneratedType<asset_fixture::EditableAsset>::Id(),
                        .displayName = Text(Loc("Tests.Inspector.EditableKind", "Editable")),
                        .open = editor::AssetOpener::CreateLambda([&opened](AssetId id) noexcept {
                            opened = id;
                            return Result<void>::Success();
                        })});
    REQUIRE(token.IsOk());
    InspectorAssetContext context = scene.Context();
    context.kinds = &kinds;
    source.SetAssetContext(context);
    REQUIRE(menu.CanEdit());
    menu.Edit();
    CHECK(opened == FixedId(AnchorId));

    // Browse: 선택기 공장이 없으면 NotReady, 있으면 설정을 받고 고르면 쓰고 닫기를 부른다.
    auto* combo = ui::ElementCast<editor::InspectorAssetCombo>(line->ChildAt(ComboChild));
    REQUIRE(combo != nullptr && combo->Menu());
    const SharedPtr<editor::InspectorAssetMenu> shared = combo->Menu();
    CHECK(editor::InspectorAssetMenu::MakeBrowser(shared, {}).Error() == ErrorCode::NotReady);
    editor::ShellExtensions extensions(allocator);
    editor::AssetPickerConfig seen{};
    Allocator* memory = &allocator;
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
        {.allocator = &allocator, .assets = &scene.assets.session, .shaper = setup.shaper});
    uint32 closed = 0;
    auto browser = editor::InspectorAssetMenu::MakeBrowser(
        shared, Delegate<void()>::CreateLambda([&closed]() noexcept { ++closed; }));
    REQUIRE(browser.IsOk());
    CHECK(seen.selection == editor::AssetPickerSelectionMode::Single &&
          seen.view == editor::AssetPickerViewMode::List &&
          seen.initialSelection == FixedId(AnchorId) && seen.focusSearch);
    REQUIRE(seen.filter.IsBound() && seen.onSelected.IsBound());
    CHECK(seen.filter.Execute(FixedId(AlphaBoltId)) && !seen.filter.Execute(FixedId(MissingId)));
    const AssetId chosen[] = {FixedId(ZetaBoltId)};
    seen.onSelected.Execute(Span<const AssetId>(chosen));
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(ZetaBoltId).value && closed == 1);
    scene.browsing.SetPickerSource(nullptr, {});
}

// 끌어 놓기(33.13절 10): Asset Browser의 끌기를 칸 어디에나 놓는다. 에셋 하나를 끌 때만 받고(UE),
// 맞으면 값을 쓰고 undo 하나다. 함께 끈 폴더는 세지 않는다. 맞지 않는 형식·읽기 전용은 거절하고
// 쓰지 않는다. 폴더만·에셋 여럿·다른 끌기는 모른 척한다.
TEST(InspectorAssetRef_Drop) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    InspectorSource source(allocator);
    const ObjectHandle one[] = {scene.first};
    REQUIRE(scene.Target(source, one));
    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);

    SharedPtr<ui::Element> cell;
    REQUIRE(MakeLine(scene.fixture, source, IconRow, cell) != nullptr);
    auto* line = ui::ElementCast<editor::InspectorAssetLine>(cell.Get());
    REQUIRE(line != nullptr);
    CHECK(line->OnDragOver(ui::DragEvent{}) == ui::DragOverReply::Unhandled);
    CHECK(!line->OnDrop(ui::DragEvent{}));

    // 폴더는 경로가 에셋과 같아도 에셋이 아니다(id가 없다).
    const ui::DragEvent folder =
        DragOf(scene.fixture, setup.shaper, {{.path = "/Game/Alpha/Anchor"}});
    CHECK(line->OnDragOver(folder) == ui::DragOverReply::Unhandled && !line->OnDrop(folder));
    const editor::AssetDragItem anchor{.path = "/Game/Alpha/Anchor", .asset = FixedId(AnchorId)};
    const editor::AssetDragItem bolt{.path = "/Game/Zeta/Bolt", .asset = FixedId(ZetaBoltId)};
    const ui::DragEvent many = DragOf(scene.fixture, setup.shaper, {anchor, bolt});
    CHECK(line->OnDragOver(many) == ui::DragOverReply::Unhandled && !line->OnDrop(many));
    // 끄는 사이에 사라진 에셋은 받지 않는다.
    const ui::DragEvent missing =
        DragOf(scene.fixture, setup.shaper,
               {{.path = "/Game/Alpha/Missing", .asset = FixedId(MissingId)}});
    CHECK(line->OnDragOver(missing) == ui::DragOverReply::Reject && !line->OnDrop(missing));
    CHECK(scene.fixture.History().UndoCount() == 0);

    const ui::DragEvent asset =
        DragOf(scene.fixture, setup.shaper, {{.path = "/Game/Alpha"}, anchor});
    CHECK(line->OnDragOver(asset) == ui::DragOverReply::Accept);
    line->OnDragLeave(asset);
    REQUIRE(line->OnDrop(asset));
    CHECK(ReadValue(source, IconRow, allocator).guid == FixedId(AnchorId).value);
    CHECK(scene.fixture.History().UndoCount() == 1);

    // 맞지 않는 형식이다.
    REQUIRE(MakeLine(scene.fixture, source, KindAssetRow, cell) != nullptr);
    line = ui::ElementCast<editor::InspectorAssetLine>(cell.Get());
    REQUIRE(line != nullptr);
    CHECK(line->OnDragOver(asset) == ui::DragOverReply::Reject && !line->OnDrop(asset));
    CHECK(scene.fixture.History().UndoCount() == 1);

    // 읽기 전용 칸이다.
    auto locked = editor::InspectorAssetMenu::ForField(
        allocator, source.Handle(source.FindKey(IconRow)), {}, true);
    REQUIRE(locked.IsOk());
    CHECK(locked.Value()->CheckDrop(FixedId(AnchorId)).Error() == ErrorCode::PermissionDenied);
}

// struct를 대신하는 에셋 칸(33.13절 11): 멤버 행이 없고 폭은 등록한 폭이다. 고르면 에셋과 형식
// 이름을 undo 하나로 쓰고, 지우면 둘 다 빈다. 허용 형식 밖은 고를 수 없다. 공장이 없으면 멤버
// 행이 보인다.
TEST(InspectorAssetRef_StructCell) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    InspectorSource source(allocator);
    const ObjectHandle one[] = {scene.first};
    REQUIRE(scene.Target(source, one));
    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);
    const uint64 key = source.FindKey(LinkRow);
    REQUIRE(key != 0);
    CHECK(source.ChildCount(key) == 2);

    const TypeId linkType = GeneratedType<world_fixture::CommandShapeAssetLink>::Id();
    REQUIRE(
        setup.editors
            .RegisterStruct(linkType, "Tests", &MakeLinkCell,
                            {.showMembers = false, .valueWidth = ui::PropertyGridAssetValueWidth})
            .IsOk());
    CHECK(source.ChildCount(key) == 0 && source.ChildKey(key, 0) == 0);
    CHECK(Describe(source, key).valueWidth == ui::PropertyGridAssetValueWidth);

    const editor::FieldHandle link = source.Handle(key);
    const auto typeName = [&]() noexcept {
        FieldValue value(allocator);
        String text(allocator);
        CHECK(link.Child("typeName").Read(value).IsOk());
        if (!value.name.IsNone()) {
            CHECK(link.NameText(value.name, text).IsOk());
        }

        return text;
    };
    const auto asset = [&]() noexcept {
        FieldValue value(allocator);
        CHECK(link.Child("asset").Read(value).IsOk());
        return value.guid;
    };

    SharedPtr<ui::Element> cell;
    ui::StackPanel* line = MakeLine(scene.fixture, source, LinkRow, cell);
    REQUIRE(line != nullptr && MenuOf(*line) != nullptr);
    editor::InspectorAssetMenu& menu = *MenuOf(*line);
    CHECK(menu.Label().SourcePattern() == StringView("None") && menu.CanClear());
    menu.Pick(FixedId(AnchorId));
    CHECK(asset() == FixedId(AnchorId).value && typeName().View() == StringView("EditableAsset"));
    CHECK(scene.fixture.History().UndoCount() == 1);
    CHECK(menu.Label().SourcePattern() == StringView("Anchor"));

    // 색인에 없는 에셋은 형식을 몰라 쓰지 않는다.
    menu.Pick(FixedId(MissingId));
    CHECK(asset() == FixedId(AnchorId).value && scene.fixture.History().UndoCount() == 1);
    REQUIRE(scene.browser.Pick({MissingId, ZetaBoltId}));
    menu.UseSelected();
    CHECK(asset() == FixedId(ZetaBoltId).value);
    menu.Clear();
    CHECK(asset() == Guid{} && typeName().IsEmpty());

    // 허용 형식 밖이다.
    CHECK(setup.editors.UnregisterOwner("Tests") == 1);
    REQUIRE(setup.editors.RegisterStruct(linkType, "Tests", &MakeClosedLinkCell).IsOk());
    CHECK(source.ChildCount(key) == 2);
    line = MakeLine(scene.fixture, source, LinkRow, cell);
    REQUIRE(line != nullptr && MenuOf(*line) != nullptr);
    CHECK(MenuOf(*line)->CheckDrop(FixedId(AnchorId)).Error() == ErrorCode::TypeMismatch);
    CHECK(setup.editors.UnregisterOwner("Tests") == 1);
}

// 배치가 줄에 준 조건은 형식이 맞는 에셋을 더 좁힌다(29장 ST6d13): 필드 행의 후보, struct 에셋
// 칸의 끌어 놓기와 Use Selected. 필드 경로 행이 아니면 줄 수 없다.
TEST(InspectorAssetRef_RowNarrowsAssets) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    ErrorCode plainRow = ErrorCode::None;
    const editor::InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<CommandShapeProbeComponent>::Id(),
         .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateLambda(
             [&plainRow](editor::InspectorLayoutBuilder& layout) noexcept {
                 const auto onlyZeta = [](AssetId asset) noexcept {
                     return asset == FixedId(ZetaBoltId);
                 };
                 editor::InspectorCustomRow plain;
                 plain.tag = "Plain";
                 plain.name = Text::FromValue("Plain");
                 plain.makeValue =
                     editor::InspectorRowFactory::CreateLambda([](Allocator&) noexcept {
                         return Result<SharedPtr<ui::Element>>::Success({});
                     });
                 plain.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(onlyZeta);
                 plainRow = layout.AddCustomRow("Assets", Move(plain)).Error();
                 editor::InspectorCustomRow icon;
                 icon.tag = "Icon";
                 icon.field = "anyAsset";
                 icon.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(onlyZeta);
                 if (auto added = layout.AddCustomRow("Assets", Move(icon)); !added) {
                     return added;
                 }

                 editor::InspectorCustomRow link;
                 link.tag = "Link";
                 link.field = "link";
                 link.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(onlyZeta);
                 return layout.AddCustomRow("Asset Link", Move(link));
             })}};
    InspectorSource source(allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle one[] = {scene.first};
    REQUIRE(scene.Target(source, one));
    CHECK(plainRow == ErrorCode::InvalidArgument);
    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);
    REQUIRE(setup.editors
                .RegisterStruct(GeneratedType<world_fixture::CommandShapeAssetLink>::Id(), "Tests",
                                &MakeLinkCell, {.showMembers = false})
                .IsOk());

    const uint64 icon = source.FindKey("CommandShapeProbeComponent/Assets/Icon");
    REQUIRE(icon != 0);
    Array<InspectorAssetChoice> choices(allocator);
    REQUIRE(source.Handle(icon).AssetChoices(choices).IsOk());
    REQUIRE(choices.Size() == 1);
    CHECK(choices[0].asset == FixedId(ZetaBoltId));
    auto rejected = source.Handle(icon).AcceptsAsset(FixedId(AnchorId));
    CHECK(rejected.IsOk() && !rejected.Value());

    SharedPtr<ui::Element> cell;
    ui::StackPanel* line =
        MakeLine(scene.fixture, source, "CommandShapeProbeComponent/Asset Link/Link", cell);
    REQUIRE(line != nullptr && MenuOf(*line) != nullptr);
    editor::InspectorAssetMenu& menu = *MenuOf(*line);
    CHECK(menu.CheckDrop(FixedId(AnchorId)).Error() == ErrorCode::TypeMismatch);
    CHECK(menu.CheckDrop(FixedId(ZetaBoltId)).IsOk());
    // 조건에 맞는 첫 선택을 쓴다.
    REQUIRE(scene.browser.Pick({AnchorId, ZetaBoltId}));
    menu.UseSelected();
    CHECK(menu.Label().SourcePattern() == StringView("Bolt"));
    REQUIRE(scene.browser.Pick({AnchorId}));
    menu.UseSelected();
    CHECK(menu.Label().SourcePattern() == StringView("Bolt"));
    CHECK(setup.editors.UnregisterOwner("Tests") == 1);
}

// 배치 RestrictFieldAsset(29장 ST6d — 필드 형을 적은 모듈이 에셋 형을 모르는 칸): 후보, 받는지,
// Use Selected, 끌어 놓기, 붙여 넣기에 걸린다. 다른 필드와 클래스 후보는 그대로고, 뒤 기록이
// 이긴다. 빈 형과 빈 이름은 InvalidArgument다.
TEST(InspectorAssetRef_RestrictFieldAsset) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    TypeId narrowed = GeneratedType<asset_fixture::EditableLinkAsset>::Id();
    bool rejectsEmpty = false;
    const editor::InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<CommandShapeProbeComponent>::Id(),
         .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateLambda(
             [&narrowed, &rejectsEmpty](editor::InspectorLayoutBuilder& layout) noexcept {
                 rejectsEmpty =
                     layout.RestrictFieldAsset("anyAsset", TypeId{}).Error() ==
                         ErrorCode::InvalidArgument &&
                     layout.RestrictFieldAsset({}, narrowed).Error() == ErrorCode::InvalidArgument;
                 // 앞의 기록은 진다. 클래스 필드에 걸어도 클래스 후보는 바뀌지 않는다.
                 const TypeId probe = GeneratedType<CommandShapeProbeComponent>::Id();
                 auto made = layout.RestrictFieldAsset("anyAsset", probe);
                 made = made ? layout.RestrictFieldAsset("kind", probe) : Move(made);
                 return made ? layout.RestrictFieldAsset("anyAsset", narrowed) : Move(made);
             })}};
    InspectorSource source(allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {scene.first};
    REQUIRE(scene.Target(source, targets));
    CHECK(rejectsEmpty);

    CellSetup setup(scene.fixture, source);
    REQUIRE(setup.ready);
    REQUIRE(scene.browser.Pick({AnchorId}));
    Array<InspectorAssetChoice> choices(allocator);
    const auto row = [&]() noexcept { return source.Handle(source.FindKey(AnyAssetRow)); };
    // 세 에셋은 모두 EditableAsset이다.
    REQUIRE(row().AssetChoices(choices).IsOk());
    CHECK(choices.IsEmpty());
    REQUIRE(row().AcceptsAsset(FixedId(AnchorId)).IsOk());
    CHECK(!row().AcceptsAsset(FixedId(AnchorId)).Value());
    CHECK(row().SelectedAsset().Error() == ErrorCode::NotFound);
    REQUIRE(source.Handle(source.FindKey(IconRow)).AssetChoices(choices).IsOk());
    CHECK(choices.Size() == 3);
    Array<editor::InspectorTypeChoice> kinds(allocator);
    REQUIRE(source.Handle(source.FindKey(KindRow)).ClassChoices(kinds).IsOk());
    CHECK(kinds.Size() == 1);

    SharedPtr<ui::Element> cell;
    REQUIRE(MakeLine(scene.fixture, source, AnyAssetRow, cell) != nullptr);
    auto* line = ui::ElementCast<editor::InspectorAssetLine>(cell.Get());
    REQUIRE(line != nullptr);
    const ui::DragEvent anchor = DragOf(
        scene.fixture, setup.shaper, {{.path = "/Game/Alpha/Anchor", .asset = FixedId(AnchorId)}});
    CHECK(line->OnDragOver(anchor) == ui::DragOverReply::Reject && !line->OnDrop(anchor));
    REQUIRE(WriteTestClipboard("/Game/Alpha/Anchor").IsOk());
    CHECK(row().ParseAsset("/Game/Alpha/Anchor").Error() == ErrorCode::TypeMismatch);
    CHECK(scene.fixture.History().UndoCount() == 0);

    narrowed = GeneratedType<asset_fixture::EditableAsset>::Id();
    REQUIRE(scene.Target(source, targets));
    REQUIRE(row().AssetChoices(choices).IsOk());
    CHECK(choices.Size() == 3);
    REQUIRE(row().SelectedAsset().IsOk());
    CHECK(row().SelectedAsset().Value() == FixedId(AnchorId));
    auto parsed = row().ParseAsset("/Game/Alpha/Anchor");
    REQUIRE(parsed.IsOk());
    CHECK(parsed.Value() == FixedId(AnchorId));
}

// 배열에 걸면 원소 행이 물려받는다. 부모 클래스의 배치로 걸어도 된다(물체의 virtualTextures —
// Docs/Design/VirtualTexture 9.1.2절).
TEST(InspectorAssetRef_RestrictFieldAssetElements) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    const ObjectHandle box = scene.fixture.MakeProbe<BoxComponent>();
    REQUIRE(!box.IsNull());
    REQUIRE(scene.fixture.world->With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
        SoftObjectRef<Object> anchor(allocator);
        auto assigned = anchor.TryAssign(FixedId(AnchorId), StringView());
        return assigned
                   ? component.SetVirtualTextures(Span<const SoftObjectRef<Object>>(&anchor, 1))
                   : Move(assigned);
    }));

    TypeId narrowed = GeneratedType<asset_fixture::EditableLinkAsset>::Id();
    const editor::InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<PrimitiveComponent>::Id(),
         .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateLambda(
             [&narrowed](editor::InspectorLayoutBuilder& layout) noexcept {
                 return layout.RestrictFieldAsset("virtualTextures", narrowed);
             })}};
    InspectorSource source(allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {box};
    REQUIRE(scene.Target(source, targets));
    const auto accepts = [&source]() noexcept {
        auto accepted =
            source.Handle(source.FindKey("BoxComponent/Virtual Texture/virtualTextures/0"))
                .AcceptsAsset(FixedId(AnchorId));
        CHECK(accepted.IsOk());
        return accepted.IsOk() && accepted.Value();
    };
    CHECK(!accepts());

    narrowed = GeneratedType<asset_fixture::EditableAsset>::Id();
    REQUIRE(scene.Target(source, targets));
    CHECK(accepts());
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
    ui::StackPanel* line = MakeLine(scene.fixture, source, IconRow, cell);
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
