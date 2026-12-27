// "Create Static Mesh" 단추의 배치와 저장 흐름 시험이다(Docs/Design/DynamicMesh 4.7·4.8절).
#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../../Runtime/ProceduralMesh/Tests/ProceduralMeshComponentTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/ProceduralMeshDetails.h"
#include "../Private/ShellStaticMeshDialogs.h"
#include "../Private/StaticMeshConversion.h"
#include "../Private/StaticMeshConversionDialogs.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/SizeBox.h>

#if ROCKS_WITH_EDITOR_DATA

namespace static_mesh_conversion_tests_file {

using namespace procedural_mesh_component_test_support;

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::InspectorLayoutBuilder;
using editor::InspectorRowUi;
using editor::PathDialogCallback;
using editor::PathPickerMode;
using editor::ShellAssetBrowsing;
using editor::ShellPathDialogArgs;
using editor::ShellStaticMeshDialogs;
using editor::StartStaticMeshConversion;
using editor::StaticMeshConversionDialogs;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

constexpr uint64 RedId = 7501;
constexpr uint32 TestUser = 0;
constexpr ContextId OutsideContext{0x4f555453, 1};

// 답을 시험이 정하는 대화 상자다.
class ScriptedDialogs final : public StaticMeshConversionDialogs {
public:
    explicit ScriptedDialogs(Allocator& allocator) noexcept
        : title(allocator), folder(allocator), name(allocator), error(allocator) {
    }

    Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                         PathDialogCallback&& done) noexcept override {
        (void)from;
        ++asked;
        mode = args.mode;
        if (!title.TryAssign(args.title.SourcePattern()) || !folder.TryAssign(args.defaultFolder) ||
            !name.TryAssign(args.defaultName)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (askError != ErrorCode::None) {
            return Result<void>::Failure(askError);
        }

        answer = Move(done);
        return Result<void>::Success();
    }

    Result<void> ShowError(const ui::Element& from, Text&& message) noexcept override {
        (void)from;
        ++errors;
        return error.TryAssign(message.SourcePattern());
    }

    // 사용자가 path로 확인했다. 창처럼 콜백을 놓고 부른다.
    void Confirm(StringView path) noexcept {
        PathDialogCallback done = Move(answer);
        done.ExecuteIfBound(path);
    }

    String title;
    String folder;
    String name;
    String error;
    PathPickerMode mode = PathPickerMode::Folder;
    PathDialogCallback answer;
    ErrorCode askError = ErrorCode::None;
    uint32 asked = 0;
    uint32 errors = 0;
};

// 사각형 하나가 있는 컴포넌트, 빈 프로젝트의 에셋 세션, 창 하나다.
struct ConversionScene {
    ConversionScene() noexcept
        : scene(env, "static-mesh-conversion", "static-mesh-conversion-engine") {
        auto made = SharedPtr<ScriptedDialogs>::TryMake(allocator, allocator);
        auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
        if (!logs.ready || !bench.ready || !env.Ready() || !made || !box ||
            !RegisterMaterialTypes(env.modules) || !RegisterMeshTypes(env.modules) ||
            !scene.Prepare(env, nullptr) || !scene.Open(env) ||
            !bench.CreateQuad(0, Quad(0.0f, 0.0f))) {
            return;
        }

        dialogs = made.Value();
        opener = box.Value();
        app.SetRoot(opener);
        ready = true;
    }

    ~ConversionScene() noexcept {
        app.SetRoot({});
        // 답하지 않은 질문의 콜백이 대화 상자를 쥔다. 창이 닫힐 때처럼 놓는다.
        if (dialogs) {
            dialogs->answer = {};
        }
    }

    void Start() noexcept {
        CHECK(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            StartStaticMeshConversion(allocator, mesh, *opener, scene.session, dialogs);
            return Result<void>::Success();
        }));
    }

    // path의 정적 메시가 가진 슬롯 수다. 에셋이 없으면 0이다.
    usize SlotCount(StringView path) noexcept {
        const AssetIndexEntry* entry = scene.Entry(path);
        if (entry == nullptr) {
            return 0;
        }

        const AssetId id = entry->id;
        EditorPackageSet& packages = scene.session.Packages();
        auto opened = packages.Open(id);
        if (!opened) {
            return 0;
        }

        auto handle = packages.Registry().FindChild(packages.Access(), opened.Value(), {});
        const StaticMesh* mesh =
            handle ? asset_test::Pointer<StaticMesh>(packages.Registry(), handle.Value()) : nullptr;
        const usize count = mesh != nullptr ? mesh->materialSlots.Size() : 0;
        CHECK(packages.Close(id));
        return count;
    }

    SystemAllocator allocator;
    LogCounts logs;
    MeshBench bench;
    AssetEnv env;
    SessionScene scene;
    ui::Application app{allocator};
    SharedPtr<ui::SizeBox> opener;
    SharedPtr<ScriptedDialogs> dialogs;
    bool ready = false;
};

TEST(StaticMeshConversion_SavesAtTheChosenPath) {
    ConversionScene test;
    REQUIRE(test.ready);
    test.Start();
    CHECK(test.dialogs->asked == 1 && test.dialogs->errors == 0);
    CHECK(test.dialogs->mode == PathPickerMode::AssetName);
    CHECK(test.dialogs->title.View() == "Choose New Static Mesh Location");
    CHECK(test.dialogs->folder.View() == "/Game");
    CHECK(test.dialogs->name.View() == "ProcMesh");
    // 묻기만 했다.
    CHECK(test.scene.Entry("/Game/ProcMesh") == nullptr);

    test.dialogs->Confirm("/Game/Rock");
    CHECK(test.dialogs->errors == 0);
    CHECK(test.SlotCount("/Game/Rock") == 1);
    CHECK(test.scene.Entry("/Game/ProcMesh") == nullptr);
    CHECK(test.scene.session.Packages().Count() == 0);
}

TEST(StaticMeshConversion_StartsInTheMeshesFolderWithAFreeName) {
    ConversionScene test;
    REQUIRE(test.ready);
    REQUIRE(test.scene.session.AddFolder("/Game/Meshes"));
    test.Start();
    CHECK(test.dialogs->folder.View() == "/Game/Meshes");
    CHECK(test.dialogs->name.View() == "ProcMesh");
    test.dialogs->Confirm("/Game/Meshes/ProcMesh");
    CHECK(test.SlotCount("/Game/Meshes/ProcMesh") == 1);

    test.Start();
    CHECK(test.dialogs->folder.View() == "/Game/Meshes");
    CHECK(test.dialogs->name.View() == "ProcMesh1");
}

// 경로를 고르는 동안 컴포넌트가 비어도 누른 때의 모양을 저장한다.
TEST(StaticMeshConversion_KeepsTheShapeOfThePress) {
    ConversionScene test;
    REQUIRE(test.ready);
    test.Start();
    REQUIRE(test.bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    test.dialogs->Confirm("/Game/Rock");
    CHECK(test.dialogs->errors == 0);
    CHECK(test.SlotCount("/Game/Rock") == 1);
}

TEST(StaticMeshConversion_AnEmptyMeshAsksNothing) {
    ConversionScene test;
    REQUIRE(test.ready);
    REQUIRE(test.bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    test.Start();
    CHECK(test.dialogs->asked == 0 && test.dialogs->errors == 1);
    CHECK(test.dialogs->error.View() ==
          "This procedural mesh has no triangles to save as a static mesh.");
}

// 이미 있는 경로와 숫자로만 된 이름은 다른 이름으로 바꾸지 않고 알린다.
TEST(StaticMeshConversion_RefusesAPathItCannotKeep) {
    ConversionScene test;
    REQUIRE(test.ready);
    test.Start();
    test.dialogs->Confirm("/Game/Rock");
    REQUIRE(test.dialogs->errors == 0);

    test.Start();
    test.dialogs->Confirm("/Game/Rock");
    CHECK(test.dialogs->errors == 1);
    CHECK(test.dialogs->error.View() == "The path ''{Path}'' is already in use.");
    CHECK(test.scene.Entry("/Game/Rock1") == nullptr);

    test.Start();
    test.dialogs->Confirm("/Game/2024");
    CHECK(test.dialogs->errors == 2);
    CHECK(test.dialogs->error.View() ==
          "The path ''{Path}'' cannot be used because the asset name has only digits.");
    CHECK(test.scene.Entry("/Game/2024") == nullptr);
    CHECK(test.scene.Entry("/Game/2024_2") == nullptr);
}

TEST(StaticMeshConversion_ReportsFailures) {
    ConversionScene test;
    REQUIRE(test.ready);
    test.dialogs->askError = ErrorCode::NotReady;
    test.Start();
    CHECK(test.dialogs->asked == 1 && test.dialogs->errors == 1);
    CHECK(test.dialogs->error.View() ==
          "The location of the new static mesh could not be chosen ({Error}).");

    // 창이 닫힌 뒤의 오류는 로그로만 남는다.
    test.dialogs->askError = ErrorCode::None;
    test.Start();
    test.app.SetRoot({});
    test.opener.Reset();
    const uint32 before = test.logs.Warnings();
    test.dialogs->Confirm("/Game/2024");
    CHECK(test.dialogs->errors == 1);
    CHECK(test.logs.Warnings() == before + 2);
}

// 저장하려고 연 머티리얼은 닫고, 앞서 열려 있던 것은 그대로 둔다.
TEST(StaticMeshConversion_ClosesTheMaterialsItOpened) {
    ConversionScene test;
    REQUIRE(test.ready);
    EditorPackageSet& packages = test.scene.session.Packages();
    {
        auto path = ParseLogicalPath(test.allocator, "/Game/M_Red");
        auto scope = test.scene.session.BeginWrite();
        REQUIRE(path && scope);
        REQUIRE(packages.Create(path.Value(), ObjectTypeIdOf<Material>(), FixedId(RedId)));
        REQUIRE(packages.Save(FixedId(RedId), scope.Value().Lock(), EditorSaveOptions{}));
    }
    SoftObjectRef<MaterialBase> material(test.allocator);
    REQUIRE(material.TryAssign(FixedId(RedId), {}));
    REQUIRE(test.bench.Edit(
        [&](ProceduralMeshComponent& mesh) noexcept { return mesh.SetMaterial(0, material); }));

    test.Start();
    test.dialogs->Confirm("/Game/Open");
    CHECK(test.dialogs->errors == 0);
    CHECK(packages.Find(FixedId(RedId)) != nullptr);
    CHECK(packages.Count() == 1);

    REQUIRE(packages.Close(FixedId(RedId)));
    test.Start();
    test.dialogs->Confirm("/Game/Closed");
    CHECK(test.dialogs->errors == 0);
    CHECK(packages.Count() == 0);
    CHECK(test.SlotCount("/Game/Closed") == 1);
}

// 셸의 창으로 오류를 보인다. 경로 대화 상자의 재료가 없으면 묻지 못한다.
TEST(StaticMeshConversion_ShellDialogs) {
    ui::DialogBench dialogs;
    REQUIRE(dialogs.Make());
    Allocator& allocator = dialogs.owner.allocator;
    ShellAssetBrowsing browsing(allocator);
    ShellStaticMeshDialogs shell(allocator, browsing, dialogs.owner.shaper, {});
    const auto asked = shell.AskPath(*dialogs.opener, {}, {});
    CHECK(!asked && asked.Error() == ErrorCode::NotReady);

    REQUIRE(shell.ShowError(*dialogs.opener, Text::FromValue("Broken")));
    CHECK(dialogs.service->opens == 1);
    auto* message = ui::ElementCast<ui::MessageDialog>(dialogs.dialogApp.GetRoot().Get());
    REQUIRE(message != nullptr);
    CHECK(message->MessageText().SourcePattern() == "Broken");
    REQUIRE(message->Close());
    CHECK(dialogs.service->closes == 1);
    REQUIRE(dialogs.DialogFrame());
}

// 확인 키로 누른다.
void Press(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = TestUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

TEST(ProceduralMeshDetails_AddsTheButton) {
    ConversionScene test;
    REQUIRE(test.ready);
    ui::DialogBench dialogs;
    REQUIRE(dialogs.Make());
    World& world = *test.bench.world;
    auto base = test.bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(base);
    const ObjectAccessContext access = world.Access();
    ShellAssetBrowsing browsing(test.allocator);
    InspectorRowUi ui;
    ui.shaper = dialogs.owner.shaper;
    ui.fontSize = 9.0f;

    const ObjectHandle second = test.bench.Add();
    const ObjectHandle targets[] = {test.bench.component, second};
    {
        // 에셋을 다룰 재료가 없는 보기다.
        InspectorLayoutBuilder layout(test.allocator, base.Value(), targets, world.Objects(),
                                      access);
        layout.SetRowUi(ui);
        REQUIRE(editor::LayoutProceduralMesh(layout));
        CHECK(layout.Customs().IsEmpty());
    }

    ui.assets = {.assets = &test.scene.session, .browsing = &browsing};
    InspectorLayoutBuilder layout(test.allocator, base.Value(), targets, world.Objects(), access);
    layout.SetRowUi(ui);
    REQUIRE(editor::LayoutProceduralMesh(layout));
    REQUIRE(layout.Customs().Size() == 1);
    const InspectorLayoutBuilder::Custom& custom = layout.Customs()[0];
    CHECK(custom.category.View() == editor::ProceduralMeshCategory);
    CHECK(custom.tag.View() == editor::CreateStaticMeshRowTag);
    CHECK(custom.row.enabled.Execute());

    auto cell = custom.row.makeValue.Execute(test.allocator);
    REQUIRE(cell);
    REQUIRE(cell.Value()->ChildCount() == 1);
    auto* button = ui::ElementCast<ui::Button>(cell.Value()->ChildAt(0));
    REQUIRE(button != nullptr);
    REQUIRE(dialogs.owner.host->TryAddChild(cell.Value()));
    // 경로 선택기가 없으므로 오류 창이 열린다. 단추에서 저장 흐름까지 이어진 것이다.
    Press(*button);
    CHECK(dialogs.service->opens == 1);
    auto* message = ui::ElementCast<ui::MessageDialog>(dialogs.dialogApp.GetRoot().Get());
    REQUIRE(message != nullptr);
    CHECK(message->MessageText().SourcePattern() ==
          "The location of the new static mesh could not be chosen ({Error}).");
    REQUIRE(message->Close());
    REQUIRE(dialogs.DialogFrame());

    // 첫 대상을 저장한다.
    REQUIRE(world.DestroyComponent(second));
    CHECK(custom.row.enabled.Execute());

    // 프로젝트를 닫으면 꺼진다. 늦게 온 누름은 아무것도 열지 않는다.
    test.scene.session.Close();
    CHECK(!custom.row.enabled.Execute());
    Press(*button);
    CHECK(dialogs.service->opens == 1);
}

// 클래스 기본값 화면의 컴포넌트처럼 World에 없으면 단추를 끈다.
TEST(ProceduralMeshDetails_NeedsAWorld) {
    ConversionScene test;
    REQUIRE(test.ready);
    auto shaper = ui::MakeShaper(test.allocator);
    REQUIRE(shaper);
    ObjectRegistry objects(test.allocator, test.bench.types, OutsideContext);
    const ObjectAccessContext access = objects.OwnerAccess();
    auto component = objects.NewObject<ProceduralMeshComponent>(
        access, ObjectTypeIdOf<ProceduralMeshComponent>());
    auto base = test.bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(component && base);
    ShellAssetBrowsing browsing(test.allocator);
    InspectorRowUi ui;
    ui.shaper = shaper;
    ui.assets = {.assets = &test.scene.session, .browsing = &browsing};
    const ObjectHandle targets[] = {component.Value().Handle()};
    InspectorLayoutBuilder layout(test.allocator, base.Value(), targets, objects, access);
    layout.SetRowUi(ui);
    REQUIRE(editor::LayoutProceduralMesh(layout));
    REQUIRE(layout.Customs().Size() == 1);
    CHECK(!layout.Customs()[0].row.enabled.Execute());
}

TEST(ProceduralMeshDetails_Registers) {
    SystemAllocator allocator;
    editor::InspectorClassLayouts layouts(allocator);
    REQUIRE(editor::RegisterProceduralMeshLayout(layouts));
    CHECK(layouts.Size() == 1);
    const auto again = editor::RegisterProceduralMeshLayout(layouts);
    CHECK(!again && again.Error() == ErrorCode::AlreadyRegistered);
    CHECK(layouts.UnregisterOwner(editor::ProceduralMeshLayoutOwner) == 1);
}

} // namespace static_mesh_conversion_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
