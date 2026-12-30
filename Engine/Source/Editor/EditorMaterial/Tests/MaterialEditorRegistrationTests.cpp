#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorRegistration.h"
#include "../Private/Preview/MaterialPreviewToolBar.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphEditorCommands.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 머티리얼 편집기 등록 시험이다(Docs/Design/MaterialEditor 5.8절 ME1c1·5.10절): Material 종류·
// 편집기·저장 전 hook을 올리고, 두 번이면 AlreadyExists, 셸 테이블 줄과 같은 종류가 이미 있으면
// 종류 등록이 AlreadyExists다. 놓으면 모두 빠진다.
namespace material_editor_registration_tests_file {

using namespace rocks;
using editor::AssetKindRegistry;
using editor::EditorCommands;
using editor::MaterialEditorRegistration;
using editor::MenuEntryKind;
using editor::MenuOutlineItem;
using editor::MenuOutlineKind;
using editor::MenuRegistry;
using editor::ShellExtensions;

namespace {

// 키로 만드는 노드의 수다(9.2절 MEN4의 표).
constexpr usize RegisteredNodeKeyCount = 21;
// 편집기 창 명령의 수다(Home·Curve·Line·Search·Stats·Apply·Preview Material).
constexpr usize MaterialEditorCommandCount = 44;

} // namespace

TEST(MaterialEditor_RegistersKindEditorAndPreSave) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    const TypeId material = ObjectTypeIdOf<Material>();

    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    CHECK(registration.IsRegistered());
    const editor::AssetKindDesc* kind = kinds.FindExact(material);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Material");
    CHECK(!kind->open.IsBound());
    CHECK(extensions.AssetEditorName(material) == editor::MaterialEditorName);
    REQUIRE(extensions.AssetEditorDisplayName(material) != nullptr);
    CHECK(extensions.AssetEditorDisplayName(material)->SourcePattern() == "Material Editor");
    // 저장 전 참조 맞춤 hook이 Material 형에 걸린다.
    CHECK(extensions.AssetPreSave().Find(material) != nullptr);
    // 머티리얼과 인스턴스의 썸네일이 있다(Docs/Design/RocksStrata 52장).
    const TypeId instance = ObjectTypeIdOf<MaterialInstance>();
    CHECK(extensions.FindAssetThumbnail(material) != nullptr);
    CHECK(extensions.FindAssetThumbnail(instance) != nullptr);
    // 인스턴스의 종류와 창과 저장 전 맞춤도 함께 올린다(Docs/Design/MaterialEditor 15.5절).
    const editor::AssetKindDesc* instanceKind = kinds.FindExact(instance);
    REQUIRE(instanceKind != nullptr);
    CHECK(instanceKind->displayName.SourcePattern() == "Material Instance");
    CHECK(extensions.AssetEditorName(instance) == editor::MaterialInstanceEditorName);
    CHECK(extensions.AssetPreSave().Find(instance) != nullptr);
    // 편집기 catalog는 첫 창을 열 때 만든다.
    CHECK(registration.Catalog() == nullptr);

    // 두 번이면 AlreadyExists, 다른 등록도 같은 셋 이름·종류를 올리지 못한다.
    CHECK(registration
              .Register(
                  {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus},
                  {})
              .Error() == ErrorCode::AlreadyExists);
    MaterialEditorRegistration other(allocator);
    CHECK(other
              .Register(
                  {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus},
                  {})
              .Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());

    registration.Release();
    CHECK(!registration.IsRegistered());
    CHECK(kinds.FindExact(material) == nullptr);
    CHECK(extensions.AssetEditorName(material).IsEmpty());
    CHECK(extensions.AssetPreSave().Find(material) == nullptr);
    CHECK(extensions.FindAssetThumbnail(material) == nullptr);
    CHECK(extensions.FindAssetThumbnail(instance) == nullptr);
    CHECK(kinds.FindExact(instance) == nullptr);
    CHECK(extensions.AssetEditorName(instance).IsEmpty());
    CHECK(extensions.AssetPreSave().Find(instance) == nullptr);

    // 놓은 뒤 다른 등록이 올릴 수 있다(앞 등록이 남기지 않았다).
    REQUIRE(other.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    other.Release();
}

// 명령 셋과 툴바(5.8절 ME1c2 세부 2·7): 셋 Strata.MaterialEditor는 부모가 GraphEditor 셋이고
// Home·Curve·Line·Stats·Apply·Preview Material·Realtime Nodes·All Node Previews(단축키 없음),
// Search(Ctrl+F), Force Refresh Previews(Space)를 가진다(범주 "Material Editor"). 편집기 툴바는
// MaterialTools(Apply·Search·Home·Live Update 하위 메뉴)·Graph(Clean Graph·Preview State 하위
// 메뉴·Hide Unrelated와 옵션 메뉴·Auto Arrange·Wires 하위 메뉴)·Stats(Stats) 순서이고 Wires 하위
// 메뉴는 Curve·Line, Live Update 하위 메뉴는 Preview Material·Realtime Nodes·All Node Previews다.
// 놓으면 셋·항목이 빠진다.
TEST(MaterialEditor_CommandSetAndToolBar) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    ui::CommandSet graphEditor(allocator);
    REQUIRE(editor::DefineGraphEditorCommands(graphEditor));
    auto graphToken = commands.RegisterSet(editor::GraphEditorCommandSetName, graphEditor);
    REQUIRE(graphToken);
    // 툴바 메뉴는 host가 창을 열 때 등록한다 — 시험이 대신 등록한다(항목은 먼저 더해져 있다).
    auto hostOwner = menus.CreateOwner("MaterialEditorTestHost");
    REQUIRE(hostOwner);

    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    REQUIRE(menus.RegisterMenu(hostOwner.Value(), editor::MaterialEditorToolBarName,
                               {.kind = editor::MenuKind::ToolBar}));

    const ui::CommandSet* set = commands.FindSet(editor::MaterialEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set->Parent() == &graphEditor);
    const Guid ids[] = {editor::MaterialEditorHomeCommand,
                        editor::MaterialEditorCurveWiresCommand,
                        editor::MaterialEditorLineWiresCommand,
                        editor::MaterialEditorApplyCommand,
                        editor::MaterialEditorLivePreviewCommand,
                        editor::MaterialEditorRealtimeNodesCommand,
                        editor::MaterialEditorAllNodePreviewsCommand,
                        editor::MaterialEditorCleanUpCommand,
                        editor::MaterialEditorHideUnconnectedPinsCommand,
                        editor::MaterialEditorFixSamplersCommand,
                        editor::MaterialEditorHideUnrelatedCommand,
                        editor::MaterialEditorLockNodeStateCommand,
                        editor::MaterialEditorFocusWholeChainCommand,
                        editor::MaterialEditorSelectFocusedNodesCommand,
                        editor::MaterialEditorQualityAllCommand,
                        editor::MaterialEditorTierMobileCommand,
                        editor::MaterialEditorHideDisabledCommand};
    for (const Guid id : ids) {
        const ui::CommandInfo* info = set->Find(id);
        REQUIRE(info != nullptr);
        CHECK(info->defaults.primary == ui::KeyChord{});
        CHECK(info->defaults.secondary == ui::KeyChord{});
        CHECK(info->category.SourcePattern() == "Material Editor");
    }

    CHECK(set->Find(editor::MaterialEditorHomeCommand)->label.SourcePattern() == "Home");
    CHECK(set->Find(editor::MaterialEditorHomeCommand)->description.SourcePattern() ==
          "Goes home on the canvas.");
    const ui::CommandInfo* search = set->Find(editor::MaterialEditorSearchCommand);
    REQUIRE(search != nullptr);
    CHECK(search->label.SourcePattern() == "Search");
    CHECK((search->defaults.primary == ui::KeyChord{.key = input::Key::F, .control = true}));
    CHECK(search->defaults.secondary == ui::KeyChord{});
    const ui::CommandInfo* stats = set->Find(editor::MaterialEditorStatsCommand);
    REQUIRE(stats != nullptr);
    CHECK(stats->label.SourcePattern() == "Stats");
    CHECK(stats->defaults.primary == ui::KeyChord{});
    const ui::CommandInfo* refresh = set->Find(editor::MaterialEditorRefreshPreviewsCommand);
    REQUIRE(refresh != nullptr);
    CHECK(refresh->label.SourcePattern() == "Force Refresh Previews");
    CHECK((refresh->defaults.primary == ui::KeyChord{.key = input::Key::Space}));
    const ui::CommandInfo* hovered = set->Find(editor::MaterialEditorPreviewHoveredNodeCommand);
    REQUIRE(hovered != nullptr);
    CHECK((hovered->defaults.primary == ui::KeyChord{.key = input::Key::Space, .shift = true}));
    const ui::CommandInfo* mask = set->Find(editor::MaterialEditorCreateComponentMaskCommand);
    REQUIRE(mask != nullptr);
    CHECK((mask->defaults.primary == ui::KeyChord{.key = input::Key::C, .shift = true}));
    CHECK(set->Find(editor::MaterialEditorConvertToParameterCommand)->label.SourcePattern() ==
          "Convert to Parameter");
    CHECK(set->Commands().Size() == MaterialEditorCommandCount);

    Array<MenuOutlineItem> outline(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorToolBarName, outline));
    REQUIRE(outline.Size() == 16);
    CHECK(outline[0].kind == MenuOutlineKind::Section);
    CHECK(outline[0].name == editor::MaterialEditorToolsSection);
    CHECK(outline[1].name == "Apply");
    CHECK(outline[1].entry == MenuEntryKind::Command);
    CHECK(outline[2].name == "Search");
    CHECK(outline[2].entry == MenuEntryKind::Command);
    CHECK(outline[3].name == "Home");
    CHECK(outline[3].entry == MenuEntryKind::Command);
    CHECK(outline[4].name == "Hierarchy");
    CHECK(outline[4].entry == MenuEntryKind::SubMenu);
    CHECK(outline[4].subMenu == editor::MaterialEditorHierarchyMenuName);
    CHECK(outline[5].name == "LiveUpdate");
    CHECK(outline[5].entry == MenuEntryKind::SubMenu);
    CHECK(outline[5].subMenu == editor::MaterialEditorLiveUpdateMenuName);
    CHECK(outline[6].kind == MenuOutlineKind::Section);
    CHECK(outline[6].name == editor::MaterialEditorGraphSection);
    CHECK(outline[7].name == "CleanGraph");
    CHECK(outline[7].entry == MenuEntryKind::SubMenu);
    CHECK(outline[7].subMenu == editor::MaterialEditorCleanGraphMenuName);
    CHECK(outline[8].name == "NodePreview");
    CHECK(outline[8].entry == MenuEntryKind::SubMenu);
    CHECK(outline[8].subMenu == editor::MaterialEditorPreviewStateMenuName);
    CHECK(outline[9].name == "HideUnrelated");
    CHECK(outline[9].entry == MenuEntryKind::Command);
    CHECK(outline[10].name == "HideUnrelatedNodesOptions");
    CHECK(outline[10].entry == MenuEntryKind::SubMenu);
    CHECK(outline[10].subMenu == editor::MaterialEditorHideUnrelatedMenuName);
    CHECK(outline[11].name == "AutoArrange");
    CHECK(outline[11].entry == MenuEntryKind::Command);
    CHECK(outline[12].name == "Wires");
    CHECK(outline[12].entry == MenuEntryKind::SubMenu);
    CHECK(outline[12].subMenu == editor::MaterialEditorWiresMenuName);
    CHECK(outline[13].kind == MenuOutlineKind::Section);
    CHECK(outline[13].name == editor::MaterialEditorStatsSection);
    CHECK(outline[14].name == "Stats");
    CHECK(outline[14].entry == MenuEntryKind::Command);
    CHECK(outline[15].name == "PlatformStats");
    CHECK(outline[15].entry == MenuEntryKind::Command);

    // 도형 콤보 묶음은 미리보기 툴바의 View 앞이다(6.3절 6). View 묶음은 EditorViewport가 나중에
    // 올려도 된다 — 시험이 대신 올린다.
    REQUIRE(menus.RegisterMenu(hostOwner.Value(), editor::EditorPreviewToolbarMenuName,
                               {.kind = editor::MenuKind::ToolBar}));
    REQUIRE(menus.AddSection(hostOwner.Value(), editor::EditorPreviewToolbarMenuName,
                             {.name = editor::EditorPreviewToolbarViewSection}));
    Array<MenuOutlineItem> preview(allocator);
    REQUIRE(menus.Outline(editor::EditorPreviewToolbarMenuName, preview));
    REQUIRE(preview.Size() == 3);
    CHECK(preview[0].kind == MenuOutlineKind::Section);
    CHECK(preview[0].name == editor::MaterialPreviewMeshSection);
    CHECK(preview[1].kind == MenuOutlineKind::DynamicFill);
    CHECK(preview[2].name == editor::EditorPreviewToolbarViewSection);

    Array<MenuOutlineItem> wires(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorWiresMenuName, wires));
    REQUIRE(wires.Size() == 3);
    CHECK(wires[0].name == editor::MaterialEditorWireShapeSection);
    CHECK(wires[1].name == "CurveWires");
    CHECK(wires[2].name == "LineWires");

    Array<MenuOutlineItem> live(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorLiveUpdateMenuName, live));
    REQUIRE(live.Size() == 4);
    CHECK(live[0].name == editor::MaterialEditorLiveUpdateSection);
    CHECK(live[1].name == "LivePreview");
    CHECK(live[2].name == "RealtimeNodes");
    CHECK(live[3].name == "AllNodePreviews");

    Array<MenuOutlineItem> clean(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorCleanGraphMenuName, clean));
    REQUIRE(clean.Size() == 4);
    CHECK(clean[0].name == editor::MaterialEditorCleanGraphSection);
    CHECK(clean[1].name == "CleanUp");
    CHECK(clean[2].name == "HideUnconnectedPins");
    CHECK(clean[3].name == "FixSamplers");

    Array<MenuOutlineItem> state(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorPreviewStateMenuName, state));
    const StringView stateNames[] = {editor::MaterialEditorPreviewQualitySection,
                                     "QualityAll",
                                     "QualityEpic",
                                     "QualityHigh",
                                     "QualityMedium",
                                     "QualityLow",
                                     editor::MaterialEditorPreviewTierSection,
                                     "TierAll",
                                     "TierMobile",
                                     "TierSm5",
                                     "TierSm6",
                                     editor::MaterialEditorPreviewSwitchSection,
                                     "HideDisabled"};
    REQUIRE(state.Size() == sizeof(stateNames) / sizeof(StringView));
    for (usize index = 0; index < state.Size(); ++index) {
        CHECK(state[index].name == stateNames[index]);
    }

    Array<MenuOutlineItem> unrelated(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorHideUnrelatedMenuName, unrelated));
    REQUIRE(unrelated.Size() == 4);
    CHECK(unrelated[0].name == editor::MaterialEditorHideUnrelatedSection);
    CHECK(unrelated[1].name == "LockNodeState");
    CHECK(unrelated[2].name == "FocusWholeChain");
    CHECK(unrelated[3].name == "SelectFocusedNodes");

    // 노드 키 셋은 부모가 없다(누른 채 클릭하는 키라 편집 단축키와 겹쳐도 된다).
    const ui::CommandSet* nodeKeys = commands.FindSet(editor::MaterialNodeCommandSetName);
    REQUIRE(nodeKeys != nullptr);
    CHECK(nodeKeys->Parent() == nullptr && nodeKeys->Commands().Size() == RegisteredNodeKeyCount);

    registration.Release();
    CHECK(commands.FindSet(editor::MaterialEditorCommandSetName) == nullptr);
    CHECK(commands.FindSet(editor::MaterialNodeCommandSetName) == nullptr);
    Array<MenuOutlineItem> released(allocator);
    REQUIRE(menus.Outline(editor::MaterialEditorToolBarName, released));
    CHECK(released.IsEmpty());
    Array<MenuOutlineItem> releasedPreview(allocator);
    REQUIRE(menus.Outline(editor::EditorPreviewToolbarMenuName, releasedPreview));
    REQUIRE(releasedPreview.Size() == 1);
    CHECK(releasedPreview[0].name == editor::EditorPreviewToolbarViewSection);
    CHECK(!menus.IsRegistered(editor::MaterialEditorWiresMenuName));
    CHECK(!menus.IsRegistered(editor::MaterialEditorLiveUpdateMenuName));
    CHECK(!menus.IsRegistered(editor::MaterialEditorCleanGraphMenuName));
    CHECK(!menus.IsRegistered(editor::MaterialEditorPreviewStateMenuName));
    CHECK(!menus.IsRegistered(editor::MaterialEditorHideUnrelatedMenuName));

    // 다시 올리면 같은 정의로 다시 등록한다(모듈 재시작).
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    CHECK(commands.FindSet(editor::MaterialEditorCommandSetName) == set);
    CHECK(set->Commands().Size() == MaterialEditorCommandCount);
    CHECK(commands.FindSet(editor::MaterialNodeCommandSetName) == nodeKeys);
    CHECK(nodeKeys->Commands().Size() == RegisteredNodeKeyCount);
    registration.Release();
}

// 등록 실패 되감기(ME1c2 세부 2): 셸 테이블에 Material 종류가 남아 있어 종류 등록이 AlreadyExists면
// 먼저 올린 명령 셋 등록·툴바 항목을 놓고 셋의 부모(GraphEditor)를 끊는다. 그 종류가 빠지면 다시
// 올릴 수 있다.
TEST(MaterialEditor_RegisterRollsBackOnKindClash) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    ui::CommandSet graphEditor(allocator);
    REQUIRE(editor::DefineGraphEditorCommands(graphEditor));
    auto graphToken = commands.RegisterSet(editor::GraphEditorCommandSetName, graphEditor);
    REQUIRE(graphToken);
    const TypeId material = ObjectTypeIdOf<Material>();
    const MaterialEditorRegistration::Shell shell{
        .extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus};

    // 셋을 한 번 올려 그 셋을 잡는다(다시 올리면 같은 셋이다).
    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell, {}));
    const ui::CommandSet* set = commands.FindSet(editor::MaterialEditorCommandSetName);
    REQUIRE(set != nullptr);
    registration.Release();

    auto clash = kinds.Register({.type = material, .displayName = Text(Invariant("Material"))});
    REQUIRE(clash);
    CHECK(registration.Register(shell, {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(commands.FindSet(editor::MaterialEditorCommandSetName) == nullptr);
    CHECK(commands.FindSet(editor::MaterialNodeCommandSetName) == nullptr);
    CHECK(set->Parent() == nullptr);
    CHECK(!menus.IsRegistered(editor::MaterialEditorWiresMenuName));
    CHECK(extensions.AssetEditorName(material).IsEmpty());

    clash.Value().Reset();
    REQUIRE(registration.Register(shell, {}));
    CHECK(commands.FindSet(editor::MaterialEditorCommandSetName) == set);
    CHECK(set->Parent() == &graphEditor);
    registration.Release();
    CHECK(set->Parent() == nullptr);
}

// 새 머티리얼 만들기(5.8절 ME1d 세부 2): 종류에 만드는 함수가 있고, 셸 에셋 세션이 걸리지 않은
// 셸 재료면 NotReady다(편집기 catalog도 만들지 않는다). 세션이 걸린 만들기와 저장 왕복은 Strata
// self-test(CheckNewMaterial)가 본다.
TEST(MaterialEditor_CreateNeedsAssetSession) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    const TypeId material = ObjectTypeIdOf<Material>();

    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    CHECK(kinds.CanCreate(material));
    REQUIRE(extensions.AssetSession() == nullptr);
    auto made = kinds.Create({.path = "/Game/Materials/M_New", .type = material});
    CHECK(made.Error() == ErrorCode::NotReady);
    CHECK(registration.Catalog() == nullptr);

    registration.Release();
    CHECK(!kinds.CanCreate(material));
}

// 머티리얼 함수(15.6절): 종류 하나에 만드는 방법이 셋이다(함수·레이어·혼합). 창은 머티리얼과 같은
// 편집기다. 놓으면 모두 빠진다.
TEST(MaterialEditor_RegistersFunctions) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    const TypeId function = ObjectTypeIdOf<MaterialFunction>();
    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    const editor::AssetKindDesc* kind = kinds.FindExact(function);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Material Function");
    CHECK(!kind->createSection.IsEmpty() && kinds.CanCreate(function));
    CHECK(extensions.AssetEditorName(function) == editor::MaterialEditorName);
    // 함수에는 저장할 때 맞출 참조 표가 없다.
    CHECK(extensions.AssetPreSave().Find(function) == nullptr);
    const Span<const AssetKindRegistry::Creation> creations = kinds.Creations();
    REQUIRE(creations.Size() == 2);
    CHECK(creations[0].desc.displayName.SourcePattern() == "Material Layer");
    CHECK(creations[1].desc.displayName.SourcePattern() == "Material Layer Blend");
    for (const AssetKindRegistry::Creation& creation : creations) {
        CHECK(creation.desc.type == function && creation.desc.create.IsBound());
        CHECK(!creation.desc.createSection.IsEmpty());
    }

    registration.Release();
    CHECK(kinds.FindExact(function) == nullptr && kinds.Creations().IsEmpty());
    CHECK(extensions.AssetEditorName(function).IsEmpty());
}

// 인스턴스 둘은 한 편집기로 연다(UE FMaterialInstanceEditor). 함수 인스턴스의 만들기는 한
// 줄이고, 쓰임은 부모가 정한다.
TEST(MaterialEditor_RegistersInstances) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    MenuRegistry menus(allocator);
    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register(
        {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    // 종류의 메뉴 자체는 셸의 종류 등록부가 만든다. 이 등록은 항목만 더한다.
    auto menuOwner = menus.CreateOwner("Test Menus");
    REQUIRE(menuOwner);
    const struct {
        TypeId type;
        StringView name;
        StringView menu;
    } expected[] = {{ObjectTypeIdOf<MaterialInstance>(), "Material Instance",
                     "AssetBrowser.AssetContextMenu.MaterialInstance"},
                    {ObjectTypeIdOf<MaterialFunctionInstance>(), "Material Function Instance",
                     "AssetBrowser.AssetContextMenu.MaterialFunctionInstance"}};
    for (const auto& item : expected) {
        const editor::AssetKindDesc* kind = kinds.FindExact(item.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == item.name);
        CHECK(kinds.CanCreate(item.type));
        CHECK(extensions.AssetEditorName(item.type) == "MaterialInstanceEditor");
        Array<MenuOutlineItem> outline(allocator);
        REQUIRE(menus.RegisterMenu(menuOwner.Value(), item.menu));
        CHECK(menus.Outline(item.menu, outline) && !outline.IsEmpty());
    }

    // 함수 인스턴스에는 저장할 때 맞출 참조 표가 없다.
    CHECK(extensions.AssetPreSave().Find(expected[0].type) != nullptr);
    CHECK(extensions.AssetPreSave().Find(expected[1].type) == nullptr);
    registration.Release();
    for (const auto& item : expected) {
        CHECK(kinds.FindExact(item.type) == nullptr);
        CHECK(extensions.AssetEditorName(item.type).IsEmpty());
    }
}

} // namespace material_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
