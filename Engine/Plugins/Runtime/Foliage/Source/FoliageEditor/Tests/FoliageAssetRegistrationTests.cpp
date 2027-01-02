// 식생 타입의 에셋 등록 시험이다(Docs/Design/Foliage 11.12절 FL3a7a): 종류 둘과 만들기, 정적 메시의
// 메뉴에서 만들기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../../../../Source/Editor/EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Assets/FoliageAssetRegistration.h"
#include "../Private/Tools/FoliagePackageTypeOpener.h"
#include "FoliageModeTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::test::foliage_asset_registration_tests_file {

using asset_test::AssetEnv;
using editor_session_test::SessionScene;

namespace {

constexpr Vec2 AssetScreen{800.0f, 600.0f};
constexpr StringView RockPath = "/Game/Rocks/Rock";
constexpr StringView CliffPath = "/Game/Rocks/Cliff";
constexpr StringView RockTypePath = "/Game/Rocks/Rock_FoliageType";
constexpr StringView CliffTypePath = "/Game/Rocks/Cliff_FoliageType";
constexpr usize MaxMeshFileBytes = 1024 * 1024;

// 이름 짓기와 보이기를 적어 두는 Asset Browser다.
class NamingBrowser final : public editor::AssetBrowsingProvider {
public:
    explicit NamingBrowser(Allocator& allocator) noexcept
        : folder(allocator), name(allocator), shown(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        shown.Clear();
        return shown.TryAppend(assets);
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&& args) noexcept override {
        if (isBusy) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        type = args.type;
        create = Move(args.create);
        auto kept = folder.TryAssign(args.folder);
        return kept ? name.TryAssign(args.name) : Move(kept);
    }

    String folder;
    String name;
    TypeId type{};
    editor::AssetCreator create;
    Array<AssetId> shown;
    bool isBusy = false;
};

struct RegistrationScene {
    explicit RegistrationScene(AssetEnv& env, Span<const uint8> engineMesh = {}) noexcept
        : allocator(env.allocator), session(env, "foliage-assets", "foliage-assets-engine"),
          extensions(allocator), menus(allocator), kinds(allocator), browsing(allocator),
          browser(allocator), app(allocator) {
        REQUIRE(session.Prepare(env, nullptr));
        if (!engineMesh.IsEmpty()) {
            REQUIRE(asset_database_test::WriteContentFile(allocator, session.engine,
                                                          "Shapes/Cube.rasset", engineMesh));
        }

        REQUIRE(session.Open(env) && StartScreen());
        extensions.AttachAssetSession(&session.session);
        kinds.SetTypes(&env.types);
        kinds.AttachMenus(&menus);
        auto meshKind = kinds.Register(
            {.type = ObjectTypeIdOf<StaticMesh>(), .displayName = Text(Invariant("Static Mesh"))});
        REQUIRE(meshKind && browsing.AddProvider(browser, nullptr, "AssetBrowser"));
        meshToken = Move(meshKind.Value());
    }

    ~RegistrationScene() {
        registration.Release();
        browsing.RemoveProvider(browser);
        meshToken.Reset();
        kinds.AttachMenus(nullptr);
        kinds.SetTypes(nullptr);
        extensions.AttachAssetSession(nullptr);
        notifications.Detach();
    }

    RegistrationScene(const RegistrationScene&) = delete;
    RegistrationScene& operator=(const RegistrationScene&) = delete;

    Result<void> Register() noexcept {
        return registration.Register({.kinds = kinds,
                                      .menus = menus,
                                      .extensions = extensions,
                                      .notifications = notifications},
                                     {});
    }

    AssetId MakeMesh(StringView path) noexcept {
        editor::AssetOperationReport report(allocator);
        const auto made =
            session.session.CreateAsset(path, ObjectTypeIdOf<StaticMesh>(), {}, report);
        CHECK(made);
        return made ? report.id : AssetId{};
    }

    // path의 에셋이다. 없으면 0이다.
    AssetId At(StringView path) noexcept {
        const AssetIndexEntry* const entry = session.Entry(path);
        return entry != nullptr ? entry->id : AssetId{};
    }

    // path에 정적 메시 타입이 있고 그 메시가 mesh인지다. 0이면 빈 타입이다.
    bool HasMeshType(StringView path, const AssetId& mesh) noexcept {
        EditorPackageSet& packages = session.session.Packages();
        FoliagePackageTypeOpener opener(packages);
        const auto source = opener.Open(At(path));
        AssetId found;
        const auto read =
            source ? WithOpenFoliageType<FoliageTypeStaticMesh>(
                         source.Value(),
                         [&](const FoliageTypeStaticMesh& type) noexcept {
                             const auto package = packages.Registry().GetOutermost(
                                 packages.Access(), type.mesh.Handle());
                             const EditorPackageInfo* const info =
                                 package ? packages.FindByPackage(package.Value()) : nullptr;
                             found = info != nullptr ? info->id : AssetId{};
                             return Result<void>::Success();
                         })
                   : Result<void>::Failure(source.Error());
        return read && found == mesh;
    }

    // 메시를 고르고 연 메뉴에서 식생의 줄을 누른다.
    bool PressMeshMenu(Span<const AssetId> meshes) noexcept {
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *anchor);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), anchor.Get());
        editor::AssetContextMenuContext selected;
        selected.assets = meshes;
        selected.browsing = &browsing;
        editor::MenuFillContext fill;
        if (!fill.Add(selected) ||
            !menus.Fill(FoliageAssetRegistration::MeshMenuName, menu, fill)) {
            return false;
        }

        auto panel = menu.MakePanel();
        for (usize at = 0; panel && at < panel.Value()->ChildCount(); ++at) {
            auto* const row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(at));
            if (row != nullptr && row->LabelText() == "Create Static Mesh Foliage") {
                row->Invoke();
                return true;
            }
        }

        return false;
    }

    // 정적 메시의 메뉴에 식생의 묶음이 있는지다.
    bool HasMeshSection() noexcept {
        Array<editor::MenuOutlineItem> items(allocator);
        if (!menus.Outline(FoliageAssetRegistration::MeshMenuName, items)) {
            return false;
        }

        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind == editor::MenuOutlineKind::Section && item.name == "Foliage") {
                return true;
            }
        }

        return false;
    }

    usize Notices() const noexcept {
        return list->Count();
    }

    Allocator& allocator;
    SessionScene session;
    editor::ShellExtensions extensions;
    editor::MenuRegistry menus;
    editor::AssetKindRegistry kinds;
    editor::EditorNotifications notifications;
    editor::ShellAssetBrowsing browsing;
    NamingBrowser browser;
    editor::AssetKindToken meshToken;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::MenuAnchor> anchor;
    SharedPtr<ui::NotificationList> list;
    FoliageAssetRegistration registration;

private:
    bool StartScreen() noexcept {
        auto madeShaper =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto madeAnchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
        if (!madeShaper || !madeRoot || !madeAnchor) {
            return false;
        }

        shaper = madeShaper.Value();
        root = madeRoot.Value();
        anchor = madeAnchor.Value();
        auto madeList =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!madeList || !root->TryAddSlot(anchor, 0) || !root->TryAddSlot(madeList.Value(), 1)) {
            return false;
        }

        list = madeList.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        return app.UpdatePaintCache(ui::Geometry::Root(AssetScreen, {}), 1).IsOk();
    }
};

// 다른 프로젝트에서 만든 정적 메시의 파일이다.
bool ReadMeshFile(AssetEnv& env, Array<uint8>& bytes) noexcept {
    SessionScene source(env, "foliage-mesh-source", "foliage-mesh-source-engine");
    editor::AssetOperationReport report(env.allocator);
    bool existed = false;
    return source.Prepare(env, nullptr) && source.Open(env) &&
           source.session.CreateAsset("/Game/Cube", ObjectTypeIdOf<StaticMesh>(), {}, report) &&
           ReadWholeFile(platform::PhysicalFileSystem(), source.ContentPath("Cube.rasset").View(),
                         MaxMeshFileBytes, bytes, existed) &&
           existed;
}

} // namespace

// 종류 셋이 이름과 아이콘과 범주와 처음 이름과 썸네일을 갖고, 정적 메시의 메뉴에 묶음이 있다.
// 놓으면 남지 않고 다시 등록할 수 있다.
TEST(FoliageEditor_AssetKindsRegisterAndRelease) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    REQUIRE(scene.Register());
    CHECK(scene.Register().Error() == ErrorCode::AlreadyExists);

    struct Expected {
        TypeId type;
        StringView name;
        StringView defaultName;
    };
    const Expected expected[] = {
        {ObjectTypeIdOf<FoliageTypeStaticMesh>(), "Static Mesh Foliage", "NewFoliageType"},
        {ObjectTypeIdOf<FoliageTypeActor>(), "Actor Foliage", "NewActorFoliageType"},
        {ObjectTypeIdOf<FoliageSpawner>(), "Foliage Spawner", "NewFoliageSpawner"}};
    const uint32 category = editor::AssetCategoryBit(editor::AssetCategory::Foliage);
    constexpr usize KindCount = 3;
    REQUIRE(scene.kinds.Creations().Size() == KindCount);
    for (usize index = 0; index < KindCount; ++index) {
        const Expected& each = expected[index];
        const editor::AssetKindDesc* const kind = scene.kinds.FindExact(each.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == each.name && kind->categories == category);
        // 만들기는 한 곳에만 있어 메뉴에 두 번 나오지 않는다.
        CHECK(!kind->create.IsBound());
        const editor::AssetCreationDesc& creation = scene.kinds.Creations()[index].desc;
        CHECK(creation.type == each.type && creation.displayName.SourcePattern() == each.name);
        CHECK(creation.defaultName == each.defaultName && creation.categories == category);
        // 숲은 그림이 없어 아이콘으로 보인다.
        CHECK((scene.extensions.FindAssetThumbnail(each.type) != nullptr) ==
              (each.type != ObjectTypeIdOf<FoliageSpawner>()));
    }

    // 숲을 화면에 놓으면 그것을 쓰는 볼륨이 생긴다.
    const editor::AssetPlacement& placement =
        scene.kinds.FindExact(ObjectTypeIdOf<FoliageSpawner>())->placement;
    CHECK(placement.actor == ObjectTypeIdOf<FoliageVolume>() && placement.isActorField &&
          placement.rootField == "spawner");

    CHECK(scene.HasMeshSection());
    scene.registration.Release();
    scene.registration.Release();
    CHECK(scene.kinds.Count() == 1 && scene.kinds.Creations().IsEmpty() && !scene.HasMeshSection());
    CHECK(scene.extensions.FindAssetThumbnail(expected[0].type) == nullptr);
    CHECK(scene.Register() && scene.kinds.Count() == 4 && scene.HasMeshSection());
}

// 뒤의 종류가 이미 있으면 앞서 등록한 것도 남지 않는다.
TEST(FoliageEditor_AssetKindsRollBack) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    auto taken = scene.kinds.Register(
        {.type = ObjectTypeIdOf<FoliageTypeActor>(), .displayName = Text(Invariant("Taken"))});
    REQUIRE(taken);
    CHECK(scene.Register().Error() == ErrorCode::AlreadyExists);
    CHECK(scene.kinds.Count() == 2 && scene.kinds.Creations().IsEmpty() && !scene.HasMeshSection());
    taken.Value().Reset();
    CHECK(scene.Register());
}

// 새로 만들면 빈 타입이다. 이름이 있으면 고른 대로 하고, 만들지 못하면 알린다.
TEST(FoliageEditor_AssetCreationMakesEmptyTypes) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    // 타입 둘과 숲이다.
    REQUIRE(scene.Register() && scene.kinds.Creations().Size() == 3);
    const editor::AssetCreator& mesh = scene.kinds.Creations()[0].desc.create;
    const editor::AssetCreator& actor = scene.kinds.Creations()[1].desc.create;
    const auto grass =
        mesh.Execute({.path = "/Game/Grass", .type = ObjectTypeIdOf<FoliageTypeStaticMesh>()});
    const auto tree =
        actor.Execute({.path = "/Game/Tree", .type = ObjectTypeIdOf<FoliageTypeActor>()});
    REQUIRE(grass && tree);
    CHECK(scene.At("/Game/Grass") == grass.Value() && scene.HasMeshType("/Game/Grass", {}));
    const AssetIndexEntry* const entry = scene.session.Entry("/Game/Tree");
    REQUIRE(entry != nullptr);
    CHECK(entry->id == tree.Value() && entry->type == ObjectTypeIdOf<FoliageTypeActor>());
    CHECK(scene.Notices() == 0);

    const auto exact = mesh.Execute({.path = "/Game/Grass",
                                     .type = ObjectTypeIdOf<FoliageTypeStaticMesh>(),
                                     .choice = editor::AssetNameChoice::Exact});
    CHECK(!exact && scene.Notices() == 1);

    scene.extensions.AttachAssetSession(nullptr);
    CHECK(mesh.Execute({.path = "/Game/Reed", .type = ObjectTypeIdOf<FoliageTypeStaticMesh>()})
              .Error() == ErrorCode::NotReady);
    CHECK(scene.Notices() == 2);
}

// 메시 하나는 그 옆의 이름을 짓게 하고, 지은 이름으로 만든다. 브라우저가 없으면 바로 만든다.
TEST(FoliageEditor_MeshMenuNamesOneType) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    REQUIRE(scene.Register());
    const AssetId rock = scene.MakeMesh(RockPath);
    REQUIRE(scene.PressMeshMenu(Span<const AssetId>(&rock, 1)));
    CHECK(scene.browser.folder.View() == "/Game/Rocks" &&
          scene.browser.name.View() == "Rock_FoliageType");
    CHECK(scene.browser.type == ObjectTypeIdOf<FoliageTypeStaticMesh>());
    CHECK(scene.At(RockTypePath).IsNull());
    REQUIRE(scene.browser.create.IsBound());
    const auto named =
        scene.browser.create.Execute({.path = "/Game/Rocks/Boulder", .type = scene.browser.type});
    REQUIRE(named);
    CHECK(scene.At("/Game/Rocks/Boulder") == named.Value());
    CHECK(scene.HasMeshType("/Game/Rocks/Boulder", rock));

    scene.registration.CreateFromMeshes(Span<const AssetId>(&rock, 1), nullptr);
    CHECK(scene.HasMeshType(RockTypePath, rock) && scene.browser.shown.IsEmpty());

    // 이름이 차 있으면 번호를 붙여 묻는다. 다른 이름을 짓는 중이면 알린다.
    REQUIRE(scene.PressMeshMenu(Span<const AssetId>(&rock, 1)));
    CHECK(scene.browser.name.View() == "Rock_FoliageType1" && scene.Notices() == 0);
    scene.browser.isBusy = true;
    REQUIRE(scene.PressMeshMenu(Span<const AssetId>(&rock, 1)));
    CHECK(scene.Notices() == 1);
}

// 여럿은 모두 만들어 보인다. 만들지 못한 것은 알리고 나머지는 만든다.
TEST(FoliageEditor_MeshMenuMakesSeveralTypes) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    REQUIRE(scene.Register());
    const AssetId rock = scene.MakeMesh(RockPath);
    const AssetId cliff = scene.MakeMesh(CliffPath);
    const AssetId gone = scene.MakeMesh("/Game/Rocks/Gone");
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(
        scene.session.session.Delete("/Game/Rocks/Gone", editor::AssetDeleteMode::Force, report));
    const AssetId meshes[] = {rock, gone, cliff};
    REQUIRE(scene.PressMeshMenu(meshes));
    CHECK(scene.HasMeshType(RockTypePath, rock) && scene.HasMeshType(CliffTypePath, cliff));
    CHECK(!scene.browser.create.IsBound() && scene.Notices() == 1);
    REQUIRE(scene.browser.shown.Size() == 2);
    CHECK(scene.browser.shown[0] == scene.At(RockTypePath) &&
          scene.browser.shown[1] == scene.At(CliffTypePath));

    // 세션이 없으면 아무것도 만들지 않는다.
    scene.extensions.AttachAssetSession(nullptr);
    scene.registration.CreateFromMeshes(meshes, &scene.browsing);
    CHECK(scene.Notices() == 2);
    CHECK(scene.At("/Game/Rocks/Rock_FoliageType1").IsNull());
}

// 엔진의 메시는 옆에 둘 수 없어 프로젝트에 만든다.
TEST(FoliageEditor_MeshMenuKeepsEngineContent) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    Array<uint8> bytes(env.allocator);
    REQUIRE(ReadMeshFile(env, bytes));
    RegistrationScene scene(env, bytes.View());
    REQUIRE(scene.Register());
    const AssetId cube = scene.At("/Engine/Shapes/Cube");
    REQUIRE(!cube.IsNull());
    scene.registration.CreateFromMeshes(Span<const AssetId>(&cube, 1), nullptr);
    CHECK(scene.HasMeshType("/Game/Cube_FoliageType", cube) && scene.Notices() == 0);
}

// 이름을 짓는 사이에 등록을 놓으면 아무것도 만들지 않는다.
TEST(FoliageEditor_AssetReleaseEndsTheNaming) {
    AssetEnv env;
    REQUIRE(env.Ready() && foliage_mode_support::RegisterFoliageModeTypes(env.modules));
    RegistrationScene scene(env);
    REQUIRE(scene.Register());
    const AssetId rock = scene.MakeMesh(RockPath);
    REQUIRE(scene.PressMeshMenu(Span<const AssetId>(&rock, 1)));
    REQUIRE(scene.browser.create.IsBound());
    scene.registration.Release();
    const auto late =
        scene.browser.create.Execute({.path = RockTypePath, .type = scene.browser.type});
    CHECK(late.Error() == ErrorCode::Cancelled && scene.At(RockTypePath).IsNull());
}

} // namespace rocks::test::foliage_asset_registration_tests_file
#endif
