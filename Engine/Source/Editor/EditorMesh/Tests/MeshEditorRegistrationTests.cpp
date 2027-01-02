#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/PlacedAssetFieldTestSupport.h"
#include "../Private/MeshEditorRegistration.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/ThemeColors.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 메시 편집기 등록 시험이다(Docs/Design/MeshEditor 6.10절 MX1): StaticMesh·SkeletalMesh 종류·편집기
// 둘·명령 셋 둘을 올리고, 두 번이면 AlreadyExists, 종류가 이미 있으면 올린 것을 모두 되감는다.
// 놓으면 모두 빠지고, 다시 올리면 같은 셋이다.
namespace mesh_editor_registration_tests_file {

using namespace rocks;
using editor::AssetCategory;
using editor::AssetKindRegistry;
using editor::EditorCommands;
using editor::MeshEditorRegistration;
using editor::ShellExtensions;

// 시험 셸 재료다.
struct MeshEditorTestShell {
    explicit MeshEditorTestShell(Allocator& allocator) noexcept
        : extensions(allocator), kinds(allocator, nullptr), commands(allocator), menus(allocator) {
    }

    MeshEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus};
    }

    ShellExtensions extensions;
    AssetKindRegistry kinds;
    EditorCommands commands;
    editor::MenuRegistry menus;
};

TEST(MeshEditor_RegistersKindsEditorsAndCommandSets) {
    SystemAllocator allocator;
    MeshEditorTestShell shell(allocator);
    const TypeId staticMesh = ObjectTypeIdOf<StaticMesh>();
    const TypeId skeletalMesh = ObjectTypeIdOf<SkeletalMesh>();

    // 툴바 메뉴는 창을 여는 host가 올린다(여기서는 시험이 대신한다). 항목은 등록이 먼저 더해도
    // 된다.
    auto host = shell.menus.CreateOwner("Host");
    REQUIRE(host);
    REQUIRE(shell.menus.RegisterMenu(host.Value(), editor::StaticMeshEditorToolBarName,
                                     {.kind = editor::MenuKind::ToolBar}));
    REQUIRE(shell.menus.RegisterMenu(host.Value(), editor::SkeletalMeshEditorToolBarName,
                                     {.kind = editor::MenuKind::ToolBar}));

    REQUIRE(shell.menus.RegisterMenu(host.Value(), editor::StaticMeshEditorMainMenuName,
                                     {.kind = editor::MenuKind::MenuBar}));

    MeshEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(registration.IsRegistered());

    // 종류는 셸 테이블에서 옮겨 온 값이다(6.4절).
    const editor::AssetKindDesc* staticKind = shell.kinds.FindExact(staticMesh);
    REQUIRE(staticKind != nullptr);
    CHECK(staticKind->displayName.SourcePattern() == "Static Mesh");
    CHECK(staticKind->icon == ui::VectorImageKey::FromPath("AssetBrowser/StaticMesh"));
    CHECK(staticKind->tint == ui::ThemeSlot::AccentBlue);
    CHECK(staticKind->categories == editor::AssetCategoryBit(AssetCategory::Basic));
    CHECK(!staticKind->open.IsBound());
    CHECK(!staticKind->create.IsBound());
    const editor::AssetKindDesc* skeletalKind = shell.kinds.FindExact(skeletalMesh);
    REQUIRE(skeletalKind != nullptr);
    CHECK(skeletalKind->displayName.SourcePattern() == "Skeletal Mesh");
    CHECK(skeletalKind->icon == ui::VectorImageKey::FromPath("AssetBrowser/SkeletalMesh"));
    CHECK(skeletalKind->tint == ui::ThemeSlot::AccentPink);
    CHECK(skeletalKind->categories == editor::AssetCategoryBit(AssetCategory::Animation));
    CHECK(!skeletalKind->open.IsBound());
    CHECK(!skeletalKind->create.IsBound());
    // LOD 설정 에셋은 새로 만들 수 있다(MeshAnimationAssets 6.9.4절 1).
    const TypeId lodSettings = ObjectTypeIdOf<SkeletalMeshLodSettings>();
    const editor::AssetKindDesc* lodSettingsKind = shell.kinds.FindExact(lodSettings);
    REQUIRE(lodSettingsKind != nullptr);
    CHECK(lodSettingsKind->create.IsBound() && !lodSettingsKind->open.IsBound());

    // 편집기 이름·표시 이름은 UE 글 그대로다(6.1절).
    CHECK(shell.extensions.AssetEditorName(staticMesh) == editor::StaticMeshEditorName);
    REQUIRE(shell.extensions.AssetEditorDisplayName(staticMesh) != nullptr);
    CHECK(shell.extensions.AssetEditorDisplayName(staticMesh)->SourcePattern() ==
          "StaticMesh Editor");
    CHECK(shell.extensions.AssetEditorName(skeletalMesh) == editor::SkeletalMeshEditorName);
    REQUIRE(shell.extensions.AssetEditorDisplayName(skeletalMesh) != nullptr);
    CHECK(shell.extensions.AssetEditorDisplayName(skeletalMesh)->SourcePattern() ==
          "SkeletalMeshEditor");
    // 창 크기는 정하지 않는다(작업 영역의 65%로 연다). 배치 판은 종류마다 따로 오른다(6.5절
    // 1·16.5절 2·17.12절 MX9h2 1).
    const TypeId meshTypes[] = {staticMesh, skeletalMesh};
    for (const TypeId type : meshTypes) {
        uint32 width = 1;
        uint32 height = 1;
        CHECK(shell.extensions.AssetEditorWindowSize(type, width, height));
        CHECK(width == 0);
        CHECK(height == 0);
        CHECK(shell.extensions.AssetEditorLayoutVersion(type) == (type == staticMesh ? 3u : 7u));
    }

    // 명령 셋 둘에는 재임포트 넷씩이 있고 부모가 없다(6.6절·10.13절·10.14절 7). 정적 메시에는 충돌
    // 명령 열일곱(16.4절 4)과 보기 명령 아홉(16.6절 1), 스킨 메시에는 천 칠하기 토글과 칠하기 명령
    // 일곱(14.6절 1·14.8절 6), 본 보기 명령 열셋(17.5절 10), 본 자세 되돌리기 둘(17.13절 6)도
    // 있다.
    const ui::CommandSet* staticSet =
        shell.commands.FindSet(editor::StaticMeshEditorCommandSetName);
    const ui::CommandSet* skeletalSet =
        shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName);
    REQUIRE(staticSet != nullptr);
    REQUIRE(skeletalSet != nullptr);
    CHECK(staticSet == registration.StaticCommandSet());
    CHECK(skeletalSet == registration.SkeletalCommandSet());
    CHECK(staticSet->Commands().Size() == 30 &&
          staticSet->Find(editor::StaticMeshReimportCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshReimportNewFileCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshReimportLodsCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshReimportLodsNewFileCommand) != nullptr);
    CHECK(skeletalSet->Commands().Size() == 33 &&
          skeletalSet->Find(editor::SkeletalMeshClothPaintCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshReimportCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshReimportNewFileCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshReimportLodsCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshReimportLodsNewFileCommand) != nullptr);
    CHECK(skeletalSet->Find(editor::SkeletalMeshBrushRadiusUpCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshBrushRadiusDownCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshBrushStrengthUpCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshBrushStrengthDownCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshBrushFalloffUpCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshBrushFalloffDownCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshApplyClothGradientCommand) != nullptr);
    CHECK(skeletalSet->Find(editor::SkeletalMeshAddSocketCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshPasteSocketsToBoneCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshCreateMeshSocketCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshRemoveMeshSocketCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshPromoteSocketCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshResetBoneTransformsCommand) != nullptr &&
          skeletalSet->Find(editor::SkeletalMeshResetAllBoneTransformsCommand) != nullptr);
    CHECK(staticSet->Find(editor::StaticMeshAddSphereCollisionCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshFindSourceCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshShowSocketsCommand) != nullptr &&
          staticSet->Find(editor::StaticMeshShowComplexCollisionCommand) != nullptr);
    CHECK(staticSet->Parent() == nullptr);
    CHECK(skeletalSet->Parent() == nullptr);

    // 두 종류 모두 썸네일이 있다(Docs/Design/RocksStrata 52장).
    CHECK(shell.extensions.FindAssetThumbnail(staticMesh) != nullptr);
    CHECK(shell.extensions.FindAssetThumbnail(skeletalMesh) != nullptr);

    // 툴바마다 Mesh 묶음에 재임포트 단추와 펼침이 있다(10.13절 7). 정적 메시의 펼침에는 명령 넷이
    // 있고, 스킨 메시의 펼침은 열 때 메시가 읽은 원본에 맞춰 채운다(11.4절 3).
    struct ToolBarRow {
        StringView toolBar;
        StringView menu;
    };

    const ToolBarRow toolBars[] = {
        {editor::StaticMeshEditorToolBarName, editor::StaticMeshEditorReimportMenuName},
        {editor::SkeletalMeshEditorToolBarName, editor::SkeletalMeshEditorReimportMenuName}};
    for (const ToolBarRow& row : toolBars) {
        Array<editor::MenuOutlineItem> outline(allocator);
        REQUIRE(shell.menus.Outline(row.toolBar, outline));
        // 스킨 메시에는 천 칠하기 토글이(14.6절 1), 정적 메시에는 Command 묶음의 충돌 메뉴와 UV
        // 메뉴가 뒤에 있다(16.4절 3, 16.6절 8).
        const bool skeletal = row.toolBar == editor::SkeletalMeshEditorToolBarName;
        REQUIRE(outline.Size() == (skeletal ? 4 : 6));
        CHECK(!skeletal || (outline[3].entry == editor::MenuEntryKind::Command &&
                            outline[3].name == StringView("ClothPaint")));
        CHECK(skeletal || (outline[3].kind == editor::MenuOutlineKind::Section &&
                           outline[3].name == editor::MeshEditorToolBarCommandSection &&
                           outline[4].entry == editor::MenuEntryKind::SubMenu &&
                           outline[4].subMenu == editor::StaticMeshEditorCollisionMenuName &&
                           outline[5].entry == editor::MenuEntryKind::SubMenu &&
                           outline[5].subMenu == editor::StaticMeshEditorUvMenuName));
        CHECK(outline[0].kind == editor::MenuOutlineKind::Section &&
              outline[0].name == editor::MeshEditorToolBarSection);
        CHECK(outline[1].entry == editor::MenuEntryKind::Command &&
              outline[2].entry == editor::MenuEntryKind::SubMenu && outline[2].subMenu == row.menu);
        Array<editor::MenuOutlineItem> options(allocator);
        REQUIRE(shell.menus.Outline(row.menu, options));
        if (skeletal) {
            REQUIRE(options.Size() == 2);
            CHECK(options[0].kind == editor::MenuOutlineKind::Section &&
                  options[1].kind == editor::MenuOutlineKind::DynamicFill);
            continue;
        }

        REQUIRE(options.Size() == 5);
        const StringView names[] = {"ReimportMesh", "ReimportMeshWithNewFile", "ReimportAllMesh",
                                    "ReimportAllMeshWithNewFile"};
        for (usize at = 0; at < 4; ++at) {
            CHECK(options[at + 1].entry == editor::MenuEntryKind::Command &&
                  options[at + 1].name == names[at]);
        }
    }

    // 메뉴 막대의 Collision은 툴바와 같은 메뉴를 열고, 메뉴는 열 때 채우는 두 묶음이다(16.4절 3·4).
    Array<editor::MenuOutlineItem> bar(allocator);
    REQUIRE(shell.menus.Outline(editor::StaticMeshEditorMainMenuName, bar));
    REQUIRE(!bar.IsEmpty());
    CHECK(bar[bar.Size() - 1].name == editor::MeshEditorCollisionEntry &&
          bar[bar.Size() - 1].subMenu == editor::StaticMeshEditorCollisionMenuName);
    Array<editor::MenuOutlineItem> collision(allocator);
    REQUIRE(shell.menus.Outline(editor::StaticMeshEditorCollisionMenuName, collision));
    REQUIRE(collision.Size() == 4);
    CHECK(collision[0].name == editor::MeshEditorCollisionEditSection &&
          collision[1].kind == editor::MenuOutlineKind::DynamicFill &&
          collision[2].name == editor::MeshEditorCollisionToolsSection &&
          collision[3].kind == editor::MenuOutlineKind::DynamicFill);

    // Asset 메뉴는 셸이 등록하고, 여기에는 Find Source를 더한다(16.4절 3).
    REQUIRE(shell.menus.RegisterMenu(host.Value(), editor::StaticMeshEditorAssetMenuName));
    Array<editor::MenuOutlineItem> asset(allocator);
    REQUIRE(shell.menus.Outline(editor::StaticMeshEditorAssetMenuName, asset));
    REQUIRE(asset.Size() == 2);
    CHECK(asset[0].name == editor::AssetEditorAssetSection &&
          asset[1].name == editor::MeshEditorFindSourceEntry);

    // Edit 메뉴는 셸이 창마다 등록하고, 여기에는 소켓 묶음을 더한다(16.5절 8).
    CHECK(!shell.menus.IsRegistered(editor::StaticMeshEditorEditMenuName));
    REQUIRE(shell.menus.RegisterMenu(host.Value(), editor::StaticMeshEditorEditMenuName));
    Array<editor::MenuOutlineItem> edit(allocator);
    REQUIRE(shell.menus.Outline(editor::StaticMeshEditorEditMenuName, edit));
    REQUIRE(edit.Size() == 3);
    CHECK(edit[0].name == editor::MeshEditorSocketsSection &&
          edit[1].name == StringView("DeleteSocket") &&
          edit[2].name == StringView("DuplicateSocket"));

    // 두 번이면 AlreadyExists, 다른 등록도 같은 셋 이름·종류를 올리지 못한다.
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    MeshEditorRegistration other(allocator);
    CHECK(other.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());
    // 다른 등록의 실패가 앞 등록을 건드리지 않는다.
    CHECK(shell.kinds.FindExact(staticMesh) != nullptr);
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == staticSet);

    registration.Release();
    CHECK(!registration.IsRegistered());
    CHECK(shell.extensions.FindAssetThumbnail(staticMesh) == nullptr);
    CHECK(shell.extensions.FindAssetThumbnail(skeletalMesh) == nullptr);
    CHECK(shell.kinds.FindExact(staticMesh) == nullptr);
    CHECK(shell.kinds.FindExact(lodSettings) == nullptr);
    CHECK(shell.kinds.FindExact(skeletalMesh) == nullptr);
    CHECK(shell.extensions.AssetEditorName(staticMesh).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(skeletalMesh).IsEmpty());
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == nullptr);
    CHECK(shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName) == nullptr);
    CHECK(!shell.menus.IsRegistered(editor::StaticMeshEditorReimportMenuName) &&
          !shell.menus.IsRegistered(editor::SkeletalMeshEditorReimportMenuName) &&
          !shell.menus.IsRegistered(editor::StaticMeshEditorCollisionMenuName));

    // 놓은 뒤 다른 등록이 올릴 수 있다(앞 등록이 남기지 않았다).
    REQUIRE(other.Register(shell.Shell(), {}));
    other.Release();

    // 다시 올리면 같은 셋 객체다(모듈 재시작 — 6.6절 3).
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == staticSet);
    CHECK(shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName) == skeletalSet);
    registration.Release();
}

// 메시 종류는 레벨에 놓을 수 있고, 만드는 Actor의 루트에 메시를 쓴다(RocksStrata 42.10절 2).
TEST(MeshEditor_PlaceableMeshes) {
    SystemAllocator allocator;
    MeshEditorTestShell shell(allocator);
    MeshEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));

    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(RegisterWorldIntegrationTypes(modules));
    struct Row {
        TypeId mesh;
        TypeId actor;
    };
    const Row rows[] = {{ObjectTypeIdOf<StaticMesh>(), ObjectTypeIdOf<StaticMeshActor>()},
                        {ObjectTypeIdOf<SkeletalMesh>(), ObjectTypeIdOf<SkeletalMeshActor>()}};
    for (const Row& row : rows) {
        const editor::AssetPlacement* placement = shell.kinds.Placement(row.mesh);
        REQUIRE(placement != nullptr);
        CHECK(placement->actor == row.actor);
        CHECK(editor_placement_test::TakesPlacedAsset(allocator, types, placement->actor,
                                                      placement->rootField));
    }

    CHECK(modules.Unregister());
    registration.Release();
}

// 등록 실패 되감기(6.5절 3): 셸 테이블처럼 StaticMesh 종류가 먼저 있으면 AlreadyExists이고 명령 셋·
// 편집기가 남지 않는다. SkeletalMesh 종류가 먼저 있으면 앞서 올린 StaticMesh 종류·편집기도 놓는다.
// 그 종류가 빠지면 다시 올릴 수 있다.
TEST(MeshEditor_RegisterRollsBackOnKindClash) {
    SystemAllocator allocator;
    MeshEditorTestShell shell(allocator);
    const TypeId staticMesh = ObjectTypeIdOf<StaticMesh>();
    const TypeId skeletalMesh = ObjectTypeIdOf<SkeletalMesh>();
    MeshEditorRegistration registration(allocator);

    auto staticClash =
        shell.kinds.Register({.type = staticMesh, .displayName = Text(Invariant("Static Mesh"))});
    REQUIRE(staticClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == nullptr);
    CHECK(shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName) == nullptr);
    CHECK(shell.extensions.AssetEditorName(staticMesh).IsEmpty());
    CHECK(shell.kinds.FindExact(skeletalMesh) == nullptr);
    staticClash.Value().Reset();

    auto skeletalClash = shell.kinds.Register(
        {.type = skeletalMesh, .displayName = Text(Invariant("Skeletal Mesh"))});
    REQUIRE(skeletalClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.kinds.FindExact(staticMesh) == nullptr);
    CHECK(shell.extensions.AssetEditorName(staticMesh).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(skeletalMesh).IsEmpty());
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == nullptr);
    skeletalClash.Value().Reset();

    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.kinds.FindExact(staticMesh) != nullptr);
    CHECK(shell.kinds.FindExact(skeletalMesh) != nullptr);
    registration.Release();
}

// 등록 실패 되감기(6.5절 3)의 나머지 갈래: 둘째 명령 셋 이름이 이미 있으면 첫 셋도 빠지고, 스킨
// 메시 편집기가 이미 있으면 앞서 올린 셋·종류·정적 메시 편집기가 모두 빠진다.
TEST(MeshEditor_RegisterRollsBackOnCommandSetAndEditorClash) {
    SystemAllocator allocator;
    MeshEditorTestShell shell(allocator);
    const TypeId staticMesh = ObjectTypeIdOf<StaticMesh>();
    const TypeId skeletalMesh = ObjectTypeIdOf<SkeletalMesh>();
    MeshEditorRegistration registration(allocator);

    ui::CommandSet taken(allocator);
    auto setClash = shell.commands.RegisterSet(editor::SkeletalMeshEditorCommandSetName, taken);
    REQUIRE(setClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == nullptr);
    CHECK(shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName) == &taken);
    CHECK(shell.kinds.FindExact(staticMesh) == nullptr);
    setClash.Value().Reset();

    auto editorClash = shell.extensions.RegisterAssetEditor(
        skeletalMesh,
        {.name = "OtherSkeletalMeshEditor",
         .displayName = Text(Invariant("Other")),
         .make =
             editor::AssetEditorFactory::CreateLambda([](const editor::AssetEditorArgs&) noexcept {
                 return Result<editor::AssetEditorContent>::Failure(ErrorCode::NotReady);
             })});
    REQUIRE(editorClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.commands.FindSet(editor::StaticMeshEditorCommandSetName) == nullptr);
    CHECK(shell.commands.FindSet(editor::SkeletalMeshEditorCommandSetName) == nullptr);
    CHECK(shell.kinds.FindExact(staticMesh) == nullptr);
    CHECK(shell.kinds.FindExact(skeletalMesh) == nullptr);
    CHECK(shell.extensions.AssetEditorName(staticMesh).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(skeletalMesh) == "OtherSkeletalMeshEditor");
    editorClash.Value().Reset();

    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.extensions.AssetEditorName(skeletalMesh) == editor::SkeletalMeshEditorName);
    registration.Release();
}

} // namespace mesh_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
