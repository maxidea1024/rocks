#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../Private/MaterialEditorCreate.h"
#include "../Private/Apply/MaterialApplyFlow.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "../Private/Preview/MaterialPreview.h"
#include "../Private/Preview/MaterialPreviewToolBar.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 머티리얼 미리보기 시험이다(Docs/Design/MaterialEditor 6.5절 — 셸 렌더 없이): 재료가 없으면
// viewport만, 처음 도형과 슬롯 0의 머티리얼, 도형마다 메시와 회전, 고른 도형은 설정에만, 머티리얼의
// preview.mesh·도메인을 고치고 되돌리면 따라감, 도형 메뉴, Release 뒤 무동작. 메시를 실제로 올리고
// 그리는 것은 셸 self-test가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_preview_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::AssetEditorArgs;
using editor::CommandHeader;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::EditorPreviewHint;
using editor::MaterialApplyFlow;
using editor::MaterialEditorPreferences;
using editor::MaterialPreview;
using editor::MaterialPreviewProblem;
using editor::MaterialPreviewShape;

namespace {

constexpr uint64 PreviewMaterialId = 4100;
constexpr AssetId PreviewMeshA{Guid{0x4d51, 1}};
constexpr AssetId PreviewMeshB{Guid{0x4d51, 2}};
constexpr uint64 PreviewWorldTag = 0x4d50524556494557ull;

// 미리보기 World를 만드는 시험 서비스다(타입은 bench가 등록한다).
struct PreviewWorlds final : editor::PreviewWorldHost {
    explicit PreviewWorlds(AssetEnv& env) noexcept : allocator(env.allocator), types(env.types) {
    }

    ~PreviewWorlds() {
        CHECK(clients == 0);
    }

    bool IsReady() const noexcept override {
        return true;
    }

    Result<UniquePtr<World>> MakeWorld(StringView name) noexcept override {
        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Preview;
        desc.context = {PreviewWorldTag, ++made};
        auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (world) {
            if (auto initialized = world.Value()->Initialize(); !initialized) {
                return Result<UniquePtr<World>>::Failure(initialized.Error());
            }
        }

        return world;
    }

    Result<void> AddFrameClient(editor::PreviewWorldFrameClient& added) noexcept override {
        ++clients;
        last = &added;
        return Result<void>::Success();
    }

    void RemoveFrameClient(editor::PreviewWorldFrameClient& removed) noexcept override {
        --clients;
        last = last == &removed ? nullptr : last;
    }

    Allocator& allocator;
    TypeRegistry& types;
    // 마지막에 더한 쪽이다 — 장면 다음에 더하는 MaterialPreview다.
    editor::PreviewWorldFrameClient* last = nullptr;
    int32 clients = 0;
    uint64 made = 0;
};

// 저장한 머티리얼 하나와 그 편집 문서, 미리보기다.
struct MaterialBench {
    MaterialBench() noexcept
        : root("material-preview"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), documents(env.allocator),
          commands(env.allocator, documents), worlds(env), app(env.allocator) {
        ok = Make();
    }

    ~MaterialBench() {
        app.SetRoot({});
        if (preview) {
            preview->Release();
        }

        preview.Reset();
        host.Reset();
        editing.Reset();
        set.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = env.allocator;
        if (!env.Ready() || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made || !RegisterWorldTypes(env.modules) ||
            !RegisterWorldIntegrationTypes(env.modules) || !RegisterMaterialTypes(env.modules)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!packages || !packages.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(packages.Value());
        auto path = ParseLogicalPath(allocator, "/Game/Preview/M_Preview");
        auto edits = UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents,
                                                      editor::TransactionLimits{});
        if (!path || !edits ||
            !set->Create(path.Value(), GeneratedType<Material>::Id(), FixedId(PreviewMaterialId)) ||
            !edits.Value()->Start()) {
            return false;
        }

        editing = Move(edits.Value());
        auto opened = editing->OpenDocument(FixedId(PreviewMaterialId));
        auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<MaterialPreview>::TryMake(allocator, allocator);
        if (!opened || !text || !overlay || !made) {
            return false;
        }

        document = opened.Value();
        shaper = SharedPtr<ui::TextShaper>(text.Value());
        host = Move(overlay.Value());
        preview = Move(made.Value());
        app.SetRoot(host);
        return true;
    }

    AssetEditorArgs Args(bool withWorlds = true) noexcept {
        AssetEditorArgs args;
        args.details.allocator = &env.allocator;
        args.details.document = document;
        args.details.commands = &commands;
        args.details.object = Edited();
        args.details.shaper = shaper;
        args.preview.worlds = withWorlds ? &worlds : nullptr;
        return args;
    }

    ObjectHandle Edited() noexcept {
        return RepresentativeOf(*set, PreviewMaterialId);
    }

    // 머티리얼의 path 값을 명령으로 쓴다.
    bool Write(StringView path, const FieldValue& value) noexcept {
        PropertyPathBuffer field;
        const ObjectHandle targets[] = {Edited()};
        return ParsePropertyPath(set->Registry(), set->Access(), targets[0], path, field) &&
               commands.SetProperty(Header(), targets, field.View(), value).status ==
                   CommandStatus::Success;
    }

    bool WriteMesh(AssetId mesh) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::AssetId;
        value.guid = mesh.value;
        return Write("preview.mesh.assetId", value);
    }

    bool WriteDomain(MaterialDomain domain) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<MaterialDomain>::Id();
        value.signedInteger = static_cast<int64>(domain);
        return Write("traits.domain", value);
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = editor::AnyRevision;
        return header;
    }

    void SceneFrame() noexcept {
        if (worlds.last != nullptr) {
            worlds.last->UpdateFrame(0.0);
        }
    }

    // 미리보기 메시 component에서 read(component)의 값을 읽는다(읽지 못하면 fallback).
    template <class T, class Read>
    T Component(T fallback, Read&& read) noexcept {
        auto value = preview->Scene()->GetWorld().With<StaticMeshComponent>(
            preview->MeshComponent(), Forward<Read>(read));
        return value ? value.Value() : fallback;
    }

    AssetId Mesh() noexcept {
        return Component(AssetId{Guid{~0ull, ~0ull}}, [](StaticMeshComponent& component) noexcept {
            return component.GetStaticMesh().asset;
        });
    }

    AssetId SlotMaterial() noexcept {
        return Component(AssetId{}, [](StaticMeshComponent& component) noexcept {
            const auto* slot = component.OverrideMaterial(0);
            return slot != nullptr ? slot->asset : AssetId{};
        });
    }

    bool IsMeshVisible() noexcept {
        return Component(
            false, [](StaticMeshComponent& component) noexcept { return component.IsVisible(); });
    }

    // 도형 메뉴를 펼친 패널로 짓는다.
    SharedPtr<ui::MenuPanel> MakeMenu() noexcept {
        Allocator* labels = &env.allocator;
        SharedPtr<ui::TextShaper> labelShaper = shaper;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            env.allocator, env.allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, labelShaper, text, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder menu(context.Value(), nullptr);
        if (!editor::FillMaterialPreviewMenu(menu, env.allocator, preview)) {
            return {};
        }

        auto panel = menu.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>{};
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    UniquePtr<AssetEditing> editing;
    AssetDocument* document = nullptr;
    PreviewWorlds worlds;
    MaterialEditorPreferences preferences;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> host;
    SharedPtr<MaterialPreview> preview;
    uint64 requests = 0;
    bool ok = false;
};

// panel의 항목을 순서대로 모은다(제목·구분선은 뺀다).
usize CollectRows(ui::MenuPanel& panel, Span<ui::MenuRow*> out) noexcept {
    usize count = 0;
    for (usize index = 0; index < panel.ChildCount(); ++index) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel.ChildAt(index));
        if (row != nullptr && count < out.Size()) {
            out[count] = row;
            ++count;
        }
    }

    return count;
}

} // namespace

// 에셋 문서가 없으면 InvalidArgument다. 셸 렌더가 없으면 안내 글을 보이는 viewport만 있고, 도형을
// 골라도 설정만 바뀐다.
TEST(MaterialPreview_BuildsWithoutRenderer) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.preview->Build(AssetEditorArgs{}, bench.preferences).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!bench.preview->Viewport());

    REQUIRE(bench.preview->Build(bench.Args(false), bench.preferences));
    REQUIRE(bench.preview->Viewport());
    CHECK(bench.preview->Scene() == nullptr && bench.worlds.made == 0);
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Unavailable);
    bench.preview->Choose({.shape = MaterialPreviewShape::Cube});
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Cube);
}

// 머티리얼의 preview.mesh를 먼저 보이고 슬롯 0에 편집 중인 머티리얼을 넣는다. 고른 도형은 설정에만
// 남고 머티리얼 문서는 그대로다. Plane만 세운다.
TEST(MaterialPreview_ShowsMaterialOnChosenMesh) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    const uint64 revision = bench.document->Revision();
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(bench.preview->Scene() != nullptr);
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Mesh);
    CHECK(bench.Mesh() == PreviewMeshA);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    CHECK(bench.Mesh() == PreviewMeshB);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));
    CHECK(bench.preferences.Values().previewMesh == PreviewMeshB);
    CHECK(bench.document->Revision() == revision);

    // 색인이 없으면(셸 에셋 세션 없음) 엔진 도형을 찾지 못해 메시 문제를 보인다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Plane});
    CHECK(bench.Mesh().IsNull());
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Mesh);
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Problem);
}

// 편집 중인 값을 따른다: preview.mesh를 고치거나 되돌리면 메시가 바뀌고, 도메인이 Surface가 아니면
// 까닭을 보이고 도형을 숨긴다.
TEST(MaterialPreview_FollowsDocument) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(bench.worlds.clients == 2);
    REQUIRE(bench.WriteMesh(PreviewMeshB));
    CHECK(bench.Mesh() == PreviewMeshA);
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshB);
    REQUIRE(bench.commands.Undo(bench.Header()).status == CommandStatus::Success);
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshA);

    // 다른 값을 고치면 툴바에서 고른 메시는 그대로다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    REQUIRE(bench.WriteDomain(MaterialDomain::PostProcess));
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshB);
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);
    CHECK(!bench.IsMeshVisible());
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Problem);
    REQUIRE(bench.commands.Undo(bench.Header()).status == CommandStatus::Success);
    bench.SceneFrame();
    CHECK(bench.preview->Problem() != MaterialPreviewProblem::Domain);
    CHECK(bench.IsMeshVisible());

    // 비우면 사용자 설정(방금 고른 메시)으로 돌아간다.
    REQUIRE(bench.WriteMesh({}));
    bench.SceneFrame();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Mesh);
    CHECK(bench.Mesh() == PreviewMeshB);
}

// Live Update를 끄면 그림 위에 알리고, 켜면 사라진다(12.4절). 셸 서비스가 없으면 머티리얼 자체를
// 보인다.
TEST(MaterialPreview_TellsLiveUpdateIsOff) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    Allocator& allocator = bench.env.allocator;
    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
    REQUIRE(flow);
    REQUIRE(flow.Value()->Start(
        {.material = FixedId(PreviewMaterialId), .preferences = &bench.preferences}));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences, flow.Value().Get()));
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));
    bench.SceneFrame();
    CHECK(!bench.preview->Viewport()->IsNoticeShown());
    flow.Value()->SetLive(false);
    bench.SceneFrame();
    CHECK(bench.preview->Viewport()->IsNoticeShown());
    flow.Value()->SetLive(true);
    bench.SceneFrame();
    CHECK(!bench.preview->Viewport()->IsNoticeShown());
    // 미리보기가 흐름을 빌리므로 먼저 놓는다.
    bench.preview->Release();
    flow.Value()->Stop();
}

// 메뉴는 도형 넷(라디오)과 Static Mesh, Material Slots 하위 메뉴다. 고르면 체크가 옮겨 가고, 에셋
// 선택기를 만들 셸 서비스가 없으면 하위 메뉴가 꺼진다. 미리보기를 놓은 뒤에는 아무 일도 없다.
TEST(MaterialPreview_Menu) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.preview->Build(bench.Args(false), bench.preferences));
    const SharedPtr<ui::MenuPanel> panel = bench.MakeMenu();
    REQUIRE(panel);
    ui::MenuRow* rows[8] = {};
    REQUIRE(CollectRows(*panel, rows) == 7);
    CHECK(rows[0]->IsChecked() && !rows[3]->IsChecked());
    for (usize index = 0; index < 6; ++index) {
        CHECK(rows[index]->CheckKind() == ui::MenuCheckKind::Radio);
        CHECK(rows[index]->HasSubMenu() == (index == 5));
        CHECK(rows[index]->IsEnabled() == (index != 5));
    }

    // 메시를 로드하기 전에는 슬롯이 없다.
    CHECK(rows[6]->HasSubMenu() && !rows[6]->IsEnabled());

    rows[3]->Invoke();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(!rows[0]->IsChecked() && rows[3]->IsChecked());

    bench.preview->Release();
    rows[1]->Invoke();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Cube);
}

// 처음에는 0번 슬롯만 편집 중인 머티리얼이다. 끄면 메시의 원래 머티리얼로 돌아가고, 고른 슬롯은
// 설정에 남아 다음 창이 쓴다. 모두 켜고 끄기는 지금 메시에 있는 슬롯만 바꾼다.
TEST(MaterialPreview_ChosenSlots) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preferences.SetPreviewSlots(0b101));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    CHECK(bench.preview->IsSlotShown(0) && !bench.preview->IsSlotShown(1) &&
          bench.preview->IsSlotShown(2));
    CHECK(!bench.preview->IsSlotShown(64));
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    bench.preview->ShowSlot(0, false);
    CHECK(bench.SlotMaterial().IsNull());
    CHECK(bench.preferences.Values().previewSlots == 0b100);
    bench.preview->ShowSlot(1, true);
    CHECK(bench.preferences.Values().previewSlots == 0b110);
    // 도형을 바꿔도 고른 번호는 그대로다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    CHECK(bench.SlotMaterial().IsNull());
    bench.preview->ShowSlot(0, true);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    // 로드하지 않은 메시는 슬롯이 없어 바뀔 것도 없다.
    CHECK(bench.preview->SlotCount() == 0);
    bench.preview->ShowAllSlots(false);
    CHECK(bench.preferences.Values().previewSlots == 0b111);
    bench.preview->Release();
    bench.preview->ShowSlot(0, false);
    CHECK(bench.preferences.Values().previewSlots == 0b111);
}

// 놓으면 장면과 프레임 갱신이 사라지고 두 번 불러도 된다. viewport 요소는 남는다.
TEST(MaterialPreview_ReleaseTwice) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.preview->Build(bench.Args(), bench.preferences));
    CHECK(bench.worlds.clients == 2);
    bench.preview->Release();
    CHECK(bench.worlds.clients == 0);
    CHECK(bench.preview->Scene() == nullptr && bench.preview->Viewport());
    bench.preview->Release();
    bench.preview->Choose({.shape = MaterialPreviewShape::Cube});
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Sphere);
}

// 새 머티리얼은 정점 입력 StaticMesh를 켠 채 만들어진다(5.8절 — 없으면 셰이더가 하나도 컴파일되지
// 않아 미리보기가 기본 머티리얼로 남는다).
TEST(MaterialEditor_NewMaterialCompilesForStaticMeshes) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    ObjectRegistry& objects = bench.set->Registry();
    MaterialCookCatalog catalog(bench.env.allocator, *objects.Names());
    REQUIRE(catalog.Initialize());
    AssetDiagnostic failure;
    const editor::AssetCreateInitArgs args{.asset = FixedId(PreviewMaterialId),
                                           .object = bench.Edited(),
                                           .packages = *bench.set,
                                           .failure = &failure};
    REQUIRE(editor::FillNewMaterial(catalog.Registry(), args));
    auto name = objects.Names()->TryIntern(material::StaticMeshVertexInputName);
    REQUIRE(name);
    auto borrowed = objects.Resolve<Material>(bench.set->Access(), bench.Edited());
    REQUIRE(borrowed && borrowed.Value().Get());
    const Material& made = *borrowed.Value().Get().Value();
    CHECK(made.usage.vertexInputs.Size() == 1);
    CHECK(material::ContainsVertexInput(made.usage, name.Value()));
}

} // namespace material_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
