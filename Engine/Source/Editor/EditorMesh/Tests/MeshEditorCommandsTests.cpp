#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorCommands.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/MeshReimportMenu.h"
#include "../Private/SkeletalContentImport.h"
#include "MeshDetailsTestSupport.h"
#include "MeshImportFlowTestSupport.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>

#include <AssetDatabase/AssetSourceRoots.h>
#include <Base/InitializerList.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 메시 편집기 명령 목록 시험이다(Docs/Design/MeshEditor 10.13절 7): 두 명령이 host가 준 재임포트를
// 기록된 원본·새 파일로 부르고, 켜짐은 그 재임포트를 따른다. host가 재임포트를 주지 않았거나 내용을
// 놓았거나 창이 사라지면 꺼진다. 스킨 메시의 명령은 마지막으로 읽은 내용을 다시 읽고, 펼침은 내용을
// 따로 읽은 뒤 원본 셋을 고르는 하위 메뉴가 된다(11.4절 3·4).
namespace mesh_editor_commands_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using editor::AssetReimportMode;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;

namespace {

// 받은 요청을 적는 재임포트 대역이다.
class CountingReimport final : public editor::AssetWindowReimport {
public:
    bool CanReimport() const noexcept override {
        return enabled;
    }

    bool IsBusy() const noexcept override {
        return busy;
    }

    Result<void> Request(AssetReimportMode mode, DoneCallback&& done = {}) noexcept override {
        ++(mode == AssetReimportMode::Recorded ? recorded : newFile);
        waitsForDone = done.IsBound();
        if (holdDone) {
            held = Move(done);
        } else {
            (void)done.ExecuteIfBound(result);
        }

        return Result<void>::Success();
    }

    Result<void> SourceFile(String& out, bool& exists) const noexcept override {
        out.Clear();
        exists = false;
        return Result<void>::Success();
    }

    bool enabled = true;
    bool busy = false;
    // 끝 알림에 줄 결과다.
    bool result = true;
    // 참이면 알림을 바로 부르지 않고 held에 둔다(파일을 묻는 동안).
    bool holdDone = false;
    DoneCallback held;
    int recorded = 0;
    int newFile = 0;
    // 마지막 요청이 끝 알림을 주었는지다.
    bool waitsForDone = false;
};

// 오류 창과 알림을 세는 창이다.
class CountingWindow final : public editor::AssetEditorWindow {
public:
    AssetId Asset() const noexcept override {
        return {};
    }

    void RequestClose() noexcept override {
    }

    void ShowError(const Text&, const Text&) noexcept override {
        ++errors;
    }

    void Notify(ui::NotificationInfo&&, bool) noexcept override {
        ++notices;
    }

    uint32 errors = 0;
    uint32 notices = 0;
};

// 세부 내용 대신 빈 요소를 주는 세부 공장이다.
editor::AssetDetailsExtension EmptyDetails(Allocator& allocator) noexcept {
    Allocator* memory = &allocator;
    return {.make = editor::AssetDetailsFactory::CreateLambda(
                [memory](const editor::AssetDetailsArgs& args) noexcept {
                    (void)args;
                    auto element = SharedPtr<ui::Overlay>::TryMake(*memory, *memory);
                    if (!element) {
                        return Result<editor::AssetDetailsContent>::Failure(element.Error());
                    }

                    editor::AssetDetailsContent content;
                    content.element = SharedPtr<ui::Element>(element.Value());
                    return Result<editor::AssetDetailsContent>::Success(Move(content));
                }),
            .lease = {}};
}

// 창 하나와 그 명령 목록이다.
struct CommandBench {
    // readers를 주면 LOD도 임포트할 수 있다.
    CommandBench(Scene& scene, MeshEditorKind kind, editor::AssetWindowReimport* reimport,
                 const MeshFileReaderRegistry* readers = nullptr,
                 editor::AssetEditorWindow* host = nullptr) noexcept
        : extensions(scene.allocator), bindings(scene.allocator) {
        auto details = extensions.RegisterAssetDetails(EmptyDetails(scene.allocator));
        auto madeSet = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        auto madeWindow = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!details || !madeSet || !madeWindow ||
            !editor::DefineMeshEditorCommands(kind, *madeSet.Value())) {
            return;
        }

        token = Move(details.Value());
        const bool skeletal = kind == MeshEditorKind::Skeletal;
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = skeletal ? scene.bodyDoc : scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = skeletal ? scene.body : scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.bindings = &bindings;
        args.reimport = reimport;
        args.window = host;
        if (!madeWindow.Value()->Build(
                {.kind = kind, .editor = &args, .extensions = &extensions, .readers = readers})) {
            return;
        }

        window = Move(madeWindow.Value());
        auto made = editor::MakeMeshEditorCommandList(scene.allocator, kind, madeSet.Value(),
                                                      bindings, window);
        if (made) {
            list = Move(made.Value());
        }
    }

    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    SharedPtr<ui::CommandList> list;
};

// 읽지 못하는 메시 파일 형식 하나다(LOD와 내용 임포트를 켠다).
bool AddUnreadableFormat(MeshFileReaderRegistry& readers) noexcept {
    static constexpr StringView extensions[] = {"tlod"};
    return readers
        .Add({.name = "Lod",
              .extensions = extensions,
              .read =
                  [](Span<const AssetImportSource>, mesh_import::InterchangeMesh&) noexcept {
                      return Result<void>::Failure(ErrorCode::Unsupported);
                  }})
        .IsOk();
}

// 뿌리 "root"에 붙은 삼각형 하나를 주는 스킨 파일 형식이다. 파일 읽기는 임포터가 있는 확장자만
// 받으므로 장면의 시험 임포터와 같은 확장자다.
bool AddSkinFormat(MeshFileReaderRegistry& readers) noexcept {
    static constexpr StringView extensions[] = {"trock"};
    const auto read = [](Span<const AssetImportSource>,
                         mesh_import::InterchangeMesh& out) noexcept -> Result<void> {
        const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0)};
        const uint32 triangle[] = {0, 1, 2};
        const PolygonSpec polygons[] = {{Span<const uint32>(triangle, 3), 0}};
        if (auto added = out.AddBone("root", NoParentBone, Mat4d::Identity()); !added) {
            return added;
        }

        if (!BuildPolygonMesh(out.source, points, polygons, 1, false)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto weights = out.source.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                               MeshValueType::BoneInfluences, 1);
        if (!weights) {
            return Result<void>::Failure(weights.Error());
        }

        const BoneInfluence influence{0, BoneWeightTotal};
        for (uint32 vertex = 0; vertex < 3; ++vertex) {
            auto set = out.source.SetInfluences(weights.Value(), vertex,
                                                Span<const BoneInfluence>(&influence, 1));
            if (!set) {
                return set;
            }
        }

        return Result<void>::Success();
    };
    return readers.Add({.name = "Skin", .extensions = extensions, .read = read}).IsOk();
}

// 스킨 메시 창의 재임포트 펼침을 연 것이다. 하위 메뉴를 열 수 있게 화면 요소에 붙인다.
struct ReimportMenu {
    ReimportMenu(Scene& scene, CommandBench& bench) noexcept
        : allocator(scene.allocator), app(scene.allocator) {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!overlay) {
            return;
        }

        app.SetRoot(overlay.Value());
        app.BeginFrame();
        Allocator* labels = &allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = scene.shaper](const Text& text,
                                                const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        editor::MenuFillContext fill;
        if (!context || !fill.AddCommands(*bench.list)) {
            return;
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!editor::FillSkeletalReimportMenu(builder, fill, bench.window)) {
            return;
        }

        auto made = builder.MakePanel();
        if (!made || !overlay.Value()->TryAddSlot(made.Value(), 0)) {
            return;
        }

        panel = made.Value();
        ready = app.UpdatePaintCache(ui::Geometry::Root(Vec2(800, 600), {}), 1).IsOk();
    }

    ~ReimportMenu() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    // menu의 index번째 항목이다(제목·구분선 제외, 없으면 null).
    static ui::MenuRow* Row(ui::Element* menu, usize index) noexcept {
        for (usize at = 0; menu != nullptr && at < menu->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(menu->ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    }

    // menu의 항목 이름이 labels와 차례까지 같은지다.
    static bool Shows(ui::Element* menu, Span<const StringView> labels) noexcept {
        for (usize index = 0; index < labels.Size(); ++index) {
            const ui::MenuRow* row = Row(menu, index);
            if (row == nullptr || row->LabelText() != labels[index]) {
                return false;
            }
        }

        return Row(menu, labels.Size()) == nullptr;
    }

    // index번째 항목의 하위 메뉴를 열어 그 내용을 준다(없으면 null).
    ui::Element* OpenSub(usize index) noexcept {
        ui::MenuRow* row = Row(panel.Get(), index);
        return row != nullptr && row->OpenSubMenuFocused(0) ? row->MenuContent() : nullptr;
    }

    Allocator& allocator;
    ui::Application app;
    SharedPtr<ui::MenuPanel> panel;
    bool ready = false;
};

// 장면의 Body를 기록 없이 고쳐 content를 path에서 따로 읽은 것으로 만든다.
bool RecordContent(Scene& scene, SkeletalMeshContent content, StringView path) noexcept {
    auto borrowed = scene.Registry().ResolveForWrite<SkeletalMesh>(scene.Access(), scene.body);
    if (!borrowed) {
        return false;
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return false;
    }

    SkeletalMeshContentSources& sources = value.Value()->contentSources;
    MeshLodImportFile& file =
        content == SkeletalMeshContent::Geometry ? sources.geometry : sources.skinWeights;
    sources.last = content;
    return file.root.TryAssign(ProjectSourceRootName) && file.path.TryAssign(path);
}

} // namespace

TEST(MeshEditorCommands_Reimport) {
    Scene scene;
    REQUIRE(scene.ready);
    struct Row {
        MeshEditorKind kind;
        Guid reimport;
        Guid newFile;
    };

    const Row rows[] = {
        {MeshEditorKind::Static, editor::StaticMeshReimportCommand,
         editor::StaticMeshReimportNewFileCommand},
        {MeshEditorKind::Skeletal, editor::SkeletalMeshReimportCommand,
         editor::SkeletalMeshReimportNewFileCommand},
    };
    for (const Row& row : rows) {
        CountingReimport reimport;
        CommandBench bench(scene, row.kind, &reimport);
        REQUIRE(bench.list);
        CHECK(bench.list->IsMapped(row.reimport) && bench.list->IsMapped(row.newFile) &&
              bench.list->IsEnabled(row.reimport) && bench.list->IsEnabled(row.newFile));
        CHECK(bench.list->Execute(row.reimport) && reimport.recorded == 1 && reimport.newFile == 0);
        CHECK(bench.list->Execute(row.newFile) && reimport.recorded == 1 && reimport.newFile == 1);

        reimport.enabled = false;
        CHECK(!bench.list->IsEnabled(row.reimport) && !bench.list->IsEnabled(row.newFile) &&
              !bench.list->Execute(row.reimport) && reimport.recorded == 1);

        // 내용을 놓으면 재임포트를 더 보지 않고, 창이 사라져도 목록은 꺼진 채 남는다.
        reimport.enabled = true;
        bench.window->Release();
        CHECK(!bench.list->IsEnabled(row.reimport) && !bench.list->Execute(row.newFile));
        bench.window.Reset();
        CHECK(!bench.list->IsEnabled(row.reimport) && reimport.recorded == 1 &&
              reimport.newFile == 1);
    }

    CommandBench without(scene, MeshEditorKind::Static, nullptr);
    REQUIRE(without.list);
    CHECK(!without.list->IsEnabled(editor::StaticMeshReimportCommand) &&
          !without.list->IsEnabled(editor::StaticMeshReimportNewFileCommand));
}

// "+ LODs" 두 명령은 재임포트에 끝 알림을 주어 LOD로 이어 간다. LOD를 읽을 형식이 없으면 꺼지고,
// 기본 메시만의 두 명령은 그대로 켜져 있다.
TEST(MeshEditorCommands_ReimportLods) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    REQUIRE(AddUnreadableFormat(readers));
    struct Row {
        MeshEditorKind kind;
        Guid reimport;
        Guid lods;
        Guid lodsNewFile;
    };

    const Row rows[] = {
        {MeshEditorKind::Static, editor::StaticMeshReimportCommand,
         editor::StaticMeshReimportLodsCommand, editor::StaticMeshReimportLodsNewFileCommand},
        {MeshEditorKind::Skeletal, editor::SkeletalMeshReimportCommand,
         editor::SkeletalMeshReimportLodsCommand, editor::SkeletalMeshReimportLodsNewFileCommand},
    };
    for (const Row& row : rows) {
        CountingReimport reimport;
        CommandBench bench(scene, row.kind, &reimport, &readers);
        REQUIRE(bench.list);
        CHECK(bench.list->IsEnabled(row.lods) && bench.list->IsEnabled(row.lodsNewFile));
        CHECK(bench.list->Execute(row.lods) && reimport.recorded == 1 && reimport.waitsForDone);
        CHECK(bench.list->Execute(row.lodsNewFile) && reimport.newFile == 1 &&
              reimport.waitsForDone);
        CHECK(bench.list->Execute(row.reimport) && reimport.recorded == 2 &&
              !reimport.waitsForDone);
        reimport.enabled = false;
        CHECK(!bench.list->IsEnabled(row.lods) && !bench.list->IsEnabled(row.lodsNewFile));

        reimport.enabled = true;
        CommandBench unread(scene, row.kind, &reimport);
        REQUIRE(unread.list);
        CHECK(unread.list->IsEnabled(row.reimport) && !unread.list->IsEnabled(row.lods) &&
              !unread.list->IsEnabled(row.lodsNewFile));
    }
}

// 기본 메시가 끝나면 LOD로 이어 간다: 참이면 따로 넣은 LOD의 파일을 물으려 하고(이 창은 화면에 없어
// 묻지 못한 까닭이 오류 창 하나로 온다), 거짓이거나 그사이 내용을 놓았으면 아무 일도 없다.
TEST(MeshEditorCommands_ReimportLodsContinues) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    REQUIRE(AddUnreadableFormat(readers));
    const StringView fields[] = {"sourceLods"};
    REQUIRE(scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        CHECK(mesh.sourceLods.TryPushBack(Move(lod)));
    }));

    CountingReimport reimport;
    CountingWindow host;
    CommandBench bench(scene, MeshEditorKind::Static, &reimport, &readers, &host);
    REQUIRE(bench.list);
    reimport.result = false;
    CHECK(bench.list->Execute(editor::StaticMeshReimportLodsCommand) && host.errors == 0u);
    reimport.result = true;
    CHECK(bench.list->Execute(editor::StaticMeshReimportCommand) && host.errors == 0u);
    CHECK(bench.list->Execute(editor::StaticMeshReimportLodsCommand) && host.errors == 1u);

    reimport.holdDone = true;
    CHECK(bench.list->Execute(editor::StaticMeshReimportLodsNewFileCommand) && host.errors == 1u);
    bench.window->Release();
    CHECK(reimport.held.ExecuteIfBound(true) && host.errors == 1u);
}

// 내용을 따로 읽은 적이 없는 스킨 메시의 펼침은 명령 넷과 "Reimport Content"다. 하위 메뉴의 두
// 항목은 늘 새 파일을 묻는다(이 창은 화면에 없어 묻지 못한 까닭이 오류 창으로 온다).
TEST(MeshEditorCommands_SkeletalReimportMenu) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    REQUIRE(AddUnreadableFormat(readers));
    CountingReimport reimport;
    CountingWindow host;
    CommandBench bench(scene, MeshEditorKind::Skeletal, &reimport, &readers, &host);
    REQUIRE(bench.list);
    ReimportMenu menu(scene, bench);
    REQUIRE(menu.ready);
    const StringView rows[] = {"Reimport Mesh", "Reimport Mesh With New File",
                               "Reimport Mesh + LODs", "Reimport Mesh + LODs With New File",
                               "Reimport Content"};
    CHECK(ReimportMenu::Shows(menu.panel.Get(), rows));
    ui::Element* content = menu.OpenSub(4);
    const StringView parts[] = {"Geometry", "Skinning And Weights"};
    REQUIRE(ReimportMenu::Shows(content, parts));
    ReimportMenu::Row(content, 0)->Invoke();
    CHECK(host.errors == 1u && reimport.recorded == 0 && reimport.newFile == 0);

    bench.window->Release();
    ReimportMenu released(scene, bench);
    CHECK(!released.ready);
}

// 내용을 따로 읽은 메시의 펼침은 명령마다 원본 셋을 고르는 하위 메뉴이고, 명령 자체는 마지막으로
// 읽은 내용을 다시 읽는다.
TEST(MeshEditorCommands_SkeletalReimportSources) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    REQUIRE(AddUnreadableFormat(readers));
    CountingReimport reimport;
    CountingWindow host;
    CommandBench bench(scene, MeshEditorKind::Skeletal, &reimport, &readers, &host);
    REQUIRE(bench.list);
    CHECK(editor::LastMeshContent(bench.window) == SkeletalMeshContent::All);
    REQUIRE(RecordContent(scene, SkeletalMeshContent::Geometry, "Gone.tlod"));
    CHECK(editor::LastMeshContent(bench.window) == SkeletalMeshContent::Geometry);
    CHECK(bench.list->Execute(editor::SkeletalMeshReimportCommand) && host.errors == 1u &&
          reimport.recorded == 0);

    ReimportMenu menu(scene, bench);
    REQUIRE(menu.ready);
    const StringView rows[] = {"Reimport Mesh", "Reimport Mesh With New File",
                               "Reimport Mesh + LODs", "Reimport Mesh + LODs With New File"};
    CHECK(ReimportMenu::Shows(menu.panel.Get(), rows));
    const StringView sources[] = {"Geometry and Skinning Weights", "Geometry", "Skinning Weights"};
    const auto pick = [&](usize command, usize source) noexcept {
        ui::Element* sub = menu.OpenSub(command);
        ui::MenuRow* row =
            ReimportMenu::Shows(sub, sources) ? ReimportMenu::Row(sub, source) : nullptr;
        if (row != nullptr) {
            row->Invoke();
        }

        return row != nullptr;
    };
    CHECK(pick(0, 0) && reimport.recorded == 1 && !reimport.waitsForDone);
    CHECK(pick(1, 0) && reimport.newFile == 1 && !reimport.waitsForDone);
    CHECK(pick(2, 0) && reimport.recorded == 2 && reimport.waitsForDone);
    CHECK(pick(3, 0) && reimport.newFile == 2 && reimport.waitsForDone);
    CHECK(host.errors == 1u);
    CHECK(pick(0, 1) && host.errors == 2u && pick(3, 2) && host.errors == 3u &&
          reimport.recorded == 2 && reimport.newFile == 2);

    // 가장 최근에 전체를 읽었으면 명령은 다시 기본 재임포트다.
    REQUIRE(RecordContent(scene, SkeletalMeshContent::All, {}));
    CHECK(bench.list->Execute(editor::SkeletalMeshReimportNewFileCommand) &&
          reimport.newFile == 3 && host.errors == 3u);
}

// 내용만 다시 읽어도 "+ LODs"는 성공한 뒤 LOD로 이어 간다. LOD에는 기록된 파일이 없고 창이 화면에
// 없으므로, 이어 간 것은 LOD 파일을 묻지 못한 오류 창 하나로 드러난다.
TEST(MeshEditorCommands_ContentReimportContinuesToLods) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    mesh_import_flow_test::SourceArt files(scene);
    REQUIRE(AddSkinFormat(readers) && files.Put("Skin.trock", "skin") &&
            RecordContent(scene, SkeletalMeshContent::SkinWeights, "SourceArt/Skin.trock"));
    // LOD 1을 따로 넣은 LOD로 만든다(장면의 LOD 1은 줄여 만드는 LOD다).
    const StringView lodFields[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.percentTriangles = 1.0f;
        CHECK(!IsSkeletalMeshLodGenerated(mesh.sourceLods[1], 1) &&
              IsSkeletalMeshLodGenerated(mesh.sourceLods[2], 2));
    }));
    CountingReimport reimport;
    CountingWindow host;
    CommandBench bench(scene, MeshEditorKind::Skeletal, &reimport, &readers, &host);
    REQUIRE(bench.list);
    CHECK(bench.list->Execute(editor::SkeletalMeshReimportCommand) && host.notices == 1u &&
          host.errors == 0u);
    CHECK(bench.list->Execute(editor::SkeletalMeshReimportLodsCommand) && host.notices == 2u &&
          host.errors == 1u && reimport.recorded == 0);
}

// 창의 다른 임포트가 도는 동안은 어느 내용도 시작하지 않는다.
TEST(MeshEditorCommands_OneImportAtATime) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshFileReaderRegistry readers(scene.allocator);
    REQUIRE(AddUnreadableFormat(readers));
    CountingReimport reimport;
    CountingWindow host;
    CommandBench bench(scene, MeshEditorKind::Skeletal, &reimport, &readers, &host);
    REQUIRE(bench.list);
    for (const SkeletalMeshContent content :
         {SkeletalMeshContent::All, SkeletalMeshContent::Geometry,
          SkeletalMeshContent::SkinWeights}) {
        for (const bool withLods : {false, true}) {
            const editor::MeshReimportChoice choice{.content = content, .withLods = withLods};
            reimport.busy = false;
            CHECK(editor::CanReimportMesh(bench.window, choice));
            reimport.busy = true;
            CHECK(!editor::CanReimportMesh(bench.window, choice));
            editor::ReimportMesh(bench.window, choice);
            CHECK(reimport.recorded == 0 && host.errors == 0u && host.notices == 0u);
        }
    }
}

} // namespace mesh_editor_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
