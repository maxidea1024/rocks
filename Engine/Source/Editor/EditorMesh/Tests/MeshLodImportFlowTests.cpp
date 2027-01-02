#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshLodImport.h"
#include "MeshDetailsLodGroupTestSupport.h"
#include "MeshEditorExtensionTestSupport.h"
#include "MeshImportFlowTestSupport.h"

#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>

// LOD 임포트 흐름과 Details 행의 시험이다(Docs/Design/MeshEditor 10.14절 5·6·8): 기록된 파일은 묻지
// 않음, 파일이 없으면 물음, 취소, 묻는 동안 LOD가 바뀜, 실패하면 메시·실행 취소 기록·bulk가 그대로,
// 실행 취소와 다시 하기, 파일 이름 칸, 스킨 메시의 단추와 본 검사, 콤보 글.
namespace mesh_lod_import_flow_tests_file {

using namespace mesh_import_flow_test;
using editor::MeshLodImportMode;

namespace {

constexpr StringView LodFields[] = {"sourceLods"};
constexpr StringView RockExtensions[] = {"trock"};
constexpr StringView RockFile = "Rock_LOD1.trock";

// 시험 형식의 읽는 함수다. 파일 글이 종류다: "broken"은 실패, "empty"는 삼각형 없음, "stranger"는
// 메시에 없는 뿌리 본, 그 밖은 삼각형 둘(묶음 Red·Blue)과 본 "root"다.
Result<void> ReadRock(Span<const AssetImportSource> sources,
                      mesh_import::InterchangeMesh& out) noexcept {
    const StringView text(reinterpret_cast<const char*>(sources[0].bytes.Data()),
                          sources[0].bytes.Size());
    if (text == "broken") {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (out.skinned) {
        if (auto added = out.AddBone(text == "stranger" ? StringView("spine") : StringView("root"),
                                     NoParentBone, Mat4d::Identity());
            !added) {
            return added;
        }
    }

    if (text == "empty") {
        return Result<void>::Success();
    }

    const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0)};
    const uint32 triangle[] = {0, 1, 2};
    const PolygonSpec polygons[] = {{Span<const uint32>(triangle, 3), 0},
                                    {Span<const uint32>(triangle, 3), 1}};
    const StringView names[] = {"Red", "Blue"};
    out.discardedAttributes = text == "lossy";
    return BuildPolygonMesh(out.source, points, polygons, 2, false) && SlotNames(out.source, names)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 메시 문서 하나의 LOD 임포트다: 읽기 등록부, 파일 물음의 대역, 창의 대역.
struct Flow {
    // importAllocator는 임포트 흐름만 쓰는 할당기다(없으면 장면의 것 — 할당 실패 시험).
    Flow(Scene& scene, MeshEditorKind kind, bool withReaders = true,
         Allocator* importAllocator = nullptr,
         editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : scene(scene), kind(kind), readers(scene.allocator), app(scene.allocator),
          script(scene.allocator), window(scene.allocator, "LOD Import"), files(scene) {
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto service = SharedPtr<QueuedSystemModal>::TryMake(scene.allocator, scene.allocator);
        auto made = SharedPtr<MeshLodImport>::TryMake(
            scene.allocator, importAllocator != nullptr ? *importAllocator : scene.allocator);
        ready = root && service && made &&
                readers.Add({.name = "Rock", .extensions = RockExtensions, .read = &ReadRock});
        if (!ready) {
            return;
        }

        modal = service.Value();
        import = made.Value();
        app.SetRoot(root.Value());
        app.BeginFrame();
        ready = app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)).IsOk() &&
                import
                    ->Start({.kind = kind,
                             .document = Document(),
                             .commands = &scene.commands,
                             .mesh = Mesh(),
                             .assets = &scene.assets.session,
                             .readers = withReaders ? &readers : nullptr,
                             .window = &window,
                             .extensions = extensions})
                    .IsOk();
        import->SetElement(SharedPtr<ui::Element>(root.Value()));
        import->SetPresenter(script.Presenter());
    }

    ~Flow() noexcept {
        if (import) {
            import->Release();
        }

        app.SetRoot({});
        app.Shutdown();
    }

    AssetDocument* Document() noexcept {
        return kind == MeshEditorKind::Skeletal ? scene.bodyDoc : scene.boxDoc;
    }

    ObjectHandle Mesh() noexcept {
        return kind == MeshEditorKind::Skeletal ? scene.body : scene.box;
    }

    bool Put(StringView name, StringView text) noexcept {
        return files.Put(name, text);
    }

    bool Remove(StringView name) noexcept {
        return files.Remove(name);
    }

    // 파일 물음에서 name을 고른다(빈 이름은 취소).
    bool Pick(StringView name) noexcept {
        return files.Pick(script, name);
    }

    // 따로 넣은 LOD를 모두 다시 가져온다. 묻는 LOD마다 answers의 파일을 차례로 고른다(빈 이름은
    // 취소, 모자라면 마지막 답).
    ErrorCode ImportAll(Span<const StringView> answers = {}) noexcept {
        auto started = import->ImportCustomLods();
        for (usize at = 0; modal->Count() != 0; ++at) {
            CHECK(!import->CanImport());
            if (!answers.IsEmpty()) {
                CHECK(Pick(answers[at < answers.Size() ? at : answers.Size() - 1]));
            }

            modal->RunAll();
        }

        return started ? ErrorCode::None : started.Error();
    }

    // LOD lod를 가져온다(물으면 답까지).
    ErrorCode Import(uint32 lod, MeshLodImportMode mode = MeshLodImportMode::Recorded) noexcept {
        auto started = import->Import(lod, mode);
        modal->RunAll();
        return started ? ErrorCode::None : started.Error();
    }

    usize Lods() noexcept {
        usize count = 0;
        const auto read = [&](const auto& mesh) noexcept {
            count = mesh.sourceLods.Size();
            return true;
        };
        CHECK(kind == MeshEditorKind::Skeletal ? scene.ReadBody(read) : scene.ReadBox(read));
        return count;
    }

    usize Slots() noexcept {
        usize count = 0;
        const auto read = [&](const auto& mesh) noexcept {
            count = mesh.materialSlots.Size();
            return true;
        };
        CHECK(kind == MeshEditorKind::Skeletal ? scene.ReadBody(read) : scene.ReadBox(read));
        return count;
    }

    // LOD lod에 기록된 경로가 path인지다.
    bool Records(uint32 lod, StringView path) noexcept {
        bool same = false;
        const auto read = [&](const auto& mesh) noexcept {
            same = lod < mesh.sourceLods.Size() && mesh.sourceLods[lod].hasSource &&
                   mesh.sourceLods[lod].importFile.path.View() == path;
            return true;
        };
        CHECK(kind == MeshEditorKind::Skeletal ? scene.ReadBody(read) : scene.ReadBox(read));
        return same;
    }

    // 메시 패키지가 쥔 bulk 수다.
    usize BulkCount() noexcept {
        return BulkCountOf(scene, kind == MeshEditorKind::Skeletal ? BodyId : BoxId);
    }

    editor::TransactionHistory& History() noexcept {
        return Document()->History();
    }

    Scene& scene;
    MeshEditorKind kind;
    MeshFileReaderRegistry readers;
    ui::Application app;
    SharedPtr<QueuedSystemModal> modal;
    ScriptedFileDialog script;
    RecordingWindow window;
    SourceArt files;
    SharedPtr<MeshLodImport> import;
    bool ready = false;
};

// 흐름이 달린 Details다(보기가 먼저 부서진다).
struct FlowRows : Sections {
    explicit FlowRows(Flow& flow) noexcept
        : Sections(flow.scene, flow.kind, true, false, flow.import.Get()) {
    }

    uint64 SettingsKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("{}/LOD Settings/{}", type, tag));
        return view->FindField(persist.View()).Key();
    }

    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }
};

ui::Button* FindButton(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::Button>(
        root, [text](ui::Button& button) noexcept { return FindText(&button, text) != nullptr; });
}

ui::EditableTextBox* FindBox(ui::Element* root) noexcept {
    return FindPart<ui::EditableTextBox>(root,
                                         [](const ui::EditableTextBox&) noexcept { return true; });
}

// 칸에 text를 쳐서 초점을 잃으며 확정한다.
bool TypeText(ui::EditableTextBox& box, StringView text) noexcept {
    box.Editor().OnFocusReceived(SectionTestUser);
    const bool typed = box.Editor().SetText(text).IsOk();
    box.Editor().OnFocusLost(SectionTestUser);
    return typed;
}

// LOD lod의 법선 다시 계산을 뒤집은 값을 모은다(적용하지 않는다).
bool StageBuild(FlowRows& rows, uint32 lod) noexcept {
    const MeshBuildSettings* now = rows.layout->FindBuild(lod);
    if (now == nullptr) {
        return false;
    }

    MeshBuildSettings next = *now;
    next.recomputeNormals = !next.recomputeNormals;
    return rows.layout->StageBuild(lod, next);
}

} // namespace

// 새 LOD는 파일을 묻는다. 고르면 LOD·슬롯·기록이 실행 취소 하나로 생기고 알린다.
TEST(MeshLodImportFlow_NewLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    const usize undos = flow.History().UndoCount();
    CHECK(flow.import->CanImport());
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.script.shown == 1 && flow.script.filters == 1u && !flow.script.multiple);
    CHECK(flow.script.title.View() == "Choose a file to import a custom LOD for LOD1");
    REQUIRE(flow.Lods() == 2u);
    CHECK(flow.Slots() == 5u);
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        const StaticMeshSourceLod& lod = mesh.sourceLods[1];
        CHECK(lod.hasSource && !lod.importedWithBase && lod.build.recomputeNormals &&
              lod.build.recomputeTangents);
        CHECK(!lod.importFile.root.View().IsEmpty() &&
              EndsWith(lod.importFile.path.View(), RockFile));
        CHECK(mesh.materialSlots[4].importedSlotName == scene.Intern("Blue"));
        return true;
    }));
    CHECK(flow.History().UndoCount() == undos + 1);
    CHECK(flow.History().NextUndoTitle() == StringView("Import LOD 1"));
    CHECK(flow.window.errors == 0u && flow.window.notices == 1u && !flow.window.logLink);
    CHECK(flow.window.notice.View() == "Mesh for LOD 1 imported successfully!" &&
          flow.window.detail.View().IsEmpty());

    // 실행 취소와 다시 하기가 원본까지 되돌린다.
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(flow.Lods() == 1u && flow.Slots() == 4u);
    REQUIRE(scene.commands.Redo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(flow.Lods() == 2u && flow.Slots() == 5u);
}

// 기록된 파일이 있으면 묻지 않는다. 파일이 없으면 그 폴더에서 묻고, 새 파일을 청해도 묻는다.
TEST(MeshLodImportFlow_RecordedFile) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    REQUIRE(flow.Import(1) == ErrorCode::None && flow.script.shown == 1);

    String source(scene.allocator);
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(EndsWith(source.View(), "/SourceArt/Rock_LOD1.trock"));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.script.shown == 1 && flow.Lods() == 2u && flow.window.notices == 2u);

    // 빠뜨린 속성은 알림에 경고로 센다.
    REQUIRE(flow.Put(RockFile, "lossy"));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.logLink && flow.window.detail.View() == "1 warning. See the log.");

    REQUIRE(flow.Put("Other.trock", "rock") && flow.Pick("Other.trock"));
    CHECK(flow.Import(1, MeshLodImportMode::NewFile) == ErrorCode::None);
    CHECK(flow.script.shown == 2 && EndsWith(flow.script.directory.View(), "SourceArt"));
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(EndsWith(source.View(), "/Other.trock"));

    REQUIRE(flow.Remove("Other.trock") && flow.Pick(RockFile));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.script.shown == 3);
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(EndsWith(source.View(), "/Rock_LOD1.trock"));
}

// 적용하지 않은 빌드 설정은 9장의 규칙이다: LOD 수가 바뀌면 버리고, 있는 LOD를 다시 가져오면 빌드
// 설정이 그대로라 남는다(10.14절 6).
TEST(MeshLodImportFlow_StagedBuilds) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    FlowRows rows(flow);
    REQUIRE(rows.ready && StageBuild(rows, 0));
    REQUIRE(flow.Import(1) == ErrorCode::None && flow.Lods() == 2u);
    CHECK(!rows.layout->IsApplyNeeded());

    rows.view->FlushPending();
    REQUIRE(StageBuild(rows, 0) && StageBuild(rows, 1));
    REQUIRE(flow.Import(1) == ErrorCode::None && flow.window.notices == 2u);
    CHECK(rows.layout->IsBuildStaged(0) && rows.layout->IsBuildStaged(1));
}

// 취소하면 아무 일도 없다. 읽지 못하는 파일은 까닭을 창으로 알리고 메시·기록·bulk를 두지 않는다.
TEST(MeshLodImportFlow_CancelAndBadFiles) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready);
    const usize undos = flow.History().UndoCount();
    const usize bulks = flow.BulkCount();
    const auto untouched = [&]() noexcept {
        return flow.Lods() == 1u && flow.Slots() == 4u && flow.History().UndoCount() == undos &&
               flow.BulkCount() == bulks && flow.window.notices == 0u;
    };
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.script.shown == 1 && flow.window.errors == 0u && untouched());

    flow.script.fail = ErrorCode::Unsupported;
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 1u && untouched());
    flow.script.fail = ErrorCode::None;

    REQUIRE(flow.Put(RockFile, "broken") && flow.Pick(RockFile));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 2u && untouched());
    CHECK(flow.window.message.View().StartsWith("Failed to import LOD1: "));

    REQUIRE(flow.Put(RockFile, "empty"));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 3u && untouched());
    CHECK(flow.window.message.View() == "Failed to import LOD1: the file has no triangles.");

    REQUIRE(flow.Remove(RockFile));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 4u && untouched());

    REQUIRE(flow.Put("Rock.other", "rock") && flow.Pick("Rock.other"));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 5u && untouched());
}

// 쓰기가 실패하면(슬롯이 상한) 연 Transaction을 취소하고 넣어 둔 bulk를 뗀다. 고친 일부를 되돌리는
// 것은 EditFields 시험이 본다.
TEST(MeshLodImportFlow_FailedWriteIsReverted) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready);
    {
        // 기록에 남기지 않고 슬롯을 상한 하나 앞까지 채운다. 가져온 이름을 비워 둘 다 새 슬롯이다.
        auto borrowed = scene.Registry().ResolveForWrite<StaticMesh>(scene.Access(), scene.box);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        StaticMesh& mesh = *value.Value();
        mesh.materialSlots[0].importedSlotName = Name{};
        while (mesh.materialSlots.Size() + 1 < StaticMeshMaxMaterialSlots) {
            REQUIRE(scene.Registry().AddElement(scene.Access(), scene.box, mesh.materialSlots));
        }
    }

    const usize undos = flow.History().UndoCount();
    const usize bulks = flow.BulkCount();
    REQUIRE(flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(flow.window.errors == 1u && flow.window.notices == 0u);
    CHECK(flow.Lods() == 1u && flow.Slots() + 1 == StaticMeshMaxMaterialSlots);
    CHECK(flow.History().UndoCount() == undos && flow.BulkCount() == bulks);
    CHECK(flow.import->CanImport());
}

// 흐름의 할당이 몇 번째에서 실패해도 메시·실행 취소 기록·bulk가 그대로이거나 임포트가 끝까지 된다.
// 기록된 파일을 다시 읽어 파일 읽기·bulk 두기·쓰기의 실패를 모두 지난다.
TEST(MeshLodImportFlow_AllocationFailures) {
    Scene scene;
    REQUIRE(scene.ready);
    editor_session_test::TaggedFailAllocator failing(scene.allocator);
    Flow flow(scene, MeshEditorKind::Static, true, &failing);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    REQUIRE(flow.Import(1) == ErrorCode::None && flow.window.notices == 1u);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        const usize undos = flow.History().UndoCount();
        const usize bulks = flow.BulkCount();
        const uint32 notices = flow.window.notices;
        failing.FailOnAttempt(attempt);
        (void)flow.Import(1);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        REQUIRE(flow.Lods() == 2u && flow.Slots() == 5u && flow.import->CanImport());
        if (flow.window.notices == notices) {
            ++failures;
            REQUIRE(failed && flow.History().UndoCount() == undos && flow.BulkCount() == bulks);
        } else if (!failed) {
            break;
        }
    }

    CHECK(failures > 0u && flow.script.shown == 1);
}

// 묻는 동안 LOD 수가 바뀌면 하지 않고 알린다. 창이 닫히면 결과를 버린다.
TEST(MeshLodImportFlow_ChangesWhileAsking) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    REQUIRE(flow.import->Import(1, MeshLodImportMode::Recorded));
    CHECK(!flow.import->CanImport());
    auto second = flow.import->Import(1, MeshLodImportMode::Recorded);
    CHECK(!second && second.Error() == ErrorCode::Busy);
    REQUIRE(scene.EditBox(LodFields, [&](StaticMesh& mesh) noexcept {
        CHECK(mesh.sourceLods.TryPushBack(StaticMeshSourceLod(scene.allocator)));
    }));
    flow.modal->RunAll();
    CHECK(flow.Lods() == 2u && !flow.Records(1, RockFile) && flow.window.errors == 1u);
    CHECK(flow.window.message.View() ==
          "Failed to import LOD1: the LODs of the mesh changed while choosing the file.");
    CHECK(flow.import->CanImport());

    REQUIRE(flow.import->Import(2, MeshLodImportMode::Recorded));
    flow.import->Release();
    flow.modal->RunAll();
    CHECK(flow.Lods() == 2u && flow.window.errors == 1u && flow.window.notices == 0u);
    auto released = flow.import->Import(1, MeshLodImportMode::Recorded);
    CHECK(!released && released.Error() == ErrorCode::NotReady);
}

// "+ LODs"(10.14절 7): 따로 넣은 LOD만 차례로 다시 가져오고, 기본 메시와 함께 온 것과 생성 LOD는
// 그대로다. 실행 취소는 LOD마다 하나이고 알림은 하나다.
TEST(MeshLodImportFlow_CustomLods) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));

    // 대상이 없으면 아무 일도 없다.
    CHECK(flow.ImportAll() == ErrorCode::None);
    CHECK(flow.window.notices == 0u && flow.window.errors == 0u && flow.import->CanImport());

    REQUIRE(flow.Import(1) == ErrorCode::None && flow.Import(2) == ErrorCode::None &&
            flow.Import(3) == ErrorCode::None);
    // LOD 2는 기본 메시와 함께 온 것으로, 끝의 LOD 4는 원본 없는 생성 LOD로 둔다.
    REQUIRE(scene.EditBox(LodFields, [&](StaticMesh& mesh) noexcept {
        mesh.sourceLods[2].importedWithBase = true;
        CHECK(mesh.sourceLods.TryPushBack(StaticMeshSourceLod(scene.allocator)));
    }));
    const int shown = flow.script.shown;
    const uint32 notices = flow.window.notices;
    const usize undos = flow.History().UndoCount();
    CHECK(flow.ImportAll() == ErrorCode::None);
    CHECK(flow.script.shown == shown && flow.Lods() == 5u);
    CHECK(flow.History().UndoCount() == undos + 2 &&
          flow.History().NextUndoTitle() == StringView("Import LOD 3"));
    CHECK(flow.window.errors == 0u && flow.window.notices == notices + 1);
    CHECK(flow.window.notice.View() == "Meshes for 2 LODs imported successfully!");
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[2].importedWithBase && !mesh.sourceLods[4].hasSource);
        return true;
    }));

    // 하나뿐이면 LOD 하나를 가져온 글이고, 경고를 센다.
    REQUIRE(scene.EditBox(
        LodFields, [](StaticMesh& mesh) noexcept { mesh.sourceLods[1].importedWithBase = true; }));
    REQUIRE(flow.Put(RockFile, "lossy"));
    CHECK(flow.ImportAll() == ErrorCode::None);
    CHECK(flow.window.notice.View() == "Mesh for LOD 3 imported successfully!" &&
          flow.window.detail.View() == "1 warning. See the log." && flow.window.logLink);
}

// 파일이 없는 LOD는 하나씩 묻고, 취소한 것과 실패한 것만 건너뛴다. 실패는 창 하나에 모은다. 묻는
// 동안 LOD 수가 바뀌면 멈추고, 놓으면 남은 것을 버린다.
TEST(MeshLodImportFlow_CustomLodsAskAndFail) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Put("Bad.trock", "empty"));
    for (uint32 lod = 1; lod <= 4; ++lod) {
        REQUIRE(flow.Pick(RockFile) && flow.Import(lod) == ErrorCode::None);
    }

    // 기록된 파일을 없애면 넷 다 묻는다.
    REQUIRE(flow.Put("Other.trock", "rock") && flow.Remove(RockFile));
    int shown = flow.script.shown;
    uint32 notices = flow.window.notices;
    const StringView answers[] = {"Other.trock", "", "Bad.trock", "Bad.trock"};
    CHECK(flow.ImportAll(answers) == ErrorCode::None);
    CHECK(flow.script.shown == shown + 4 &&
          flow.script.title.View() == "Choose a file to import a custom LOD for LOD4");
    CHECK(flow.window.notices == notices + 1 &&
          flow.window.notice.View() == "Mesh for LOD 1 imported successfully!");
    CHECK(flow.window.errors == 1u && flow.window.message.View() ==
                                          "Failed to import LOD3: the file has no triangles.\n"
                                          "Failed to import LOD4: the file has no triangles.");
    CHECK(flow.Records(1, "SourceArt/Other.trock") || flow.Records(1, "Other.trock"));
    CHECK(flow.import->CanImport());

    // 파일 물음을 열지 못해도 다음 LOD로 간다(LOD 1은 기록된 파일이 있다).
    flow.modal->fail = ErrorCode::OutOfMemory;
    notices = flow.window.notices;
    CHECK(flow.ImportAll() == ErrorCode::None);
    CHECK(flow.window.notices == notices + 1 && flow.window.errors == 2u &&
          flow.import->CanImport());
    flow.modal->fail = ErrorCode::None;

    // 묻는 동안 LOD 수가 바뀌면 남은 LOD는 묻지 않는다.
    shown = flow.script.shown;
    REQUIRE(flow.import->ImportCustomLods());
    auto second = flow.import->ImportCustomLods();
    CHECK(!second && second.Error() == ErrorCode::Busy && flow.window.errors == 3u &&
          flow.window.message.View() == "Failed to reimport the custom LODs: Busy.");
    const auto addLod = [&]() noexcept {
        return scene.EditBox(LodFields, [&](StaticMesh& mesh) noexcept {
            CHECK(mesh.sourceLods.TryPushBack(StaticMeshSourceLod(scene.allocator)));
        });
    };
    REQUIRE(addLod() && flow.Pick("Other.trock"));
    flow.modal->RunAll();
    CHECK(flow.script.shown == shown + 1 && flow.modal->Count() == 0 && flow.window.errors == 4u &&
          flow.import->CanImport());
    CHECK(flow.window.message.View() ==
          "Failed to import LOD2: the LODs of the mesh changed while choosing the file.");

    // 취소했어도 마찬가지로 멈춘다(다음 LOD부터 하지 않은 까닭을 적는다).
    shown = flow.script.shown;
    REQUIRE(flow.import->ImportCustomLods() && addLod() && flow.Pick(""));
    flow.modal->RunAll();
    CHECK(flow.script.shown == shown + 1 && flow.modal->Count() == 0 && flow.window.errors == 5u &&
          flow.window.message.View() ==
              "Failed to import LOD3: the LODs of the mesh changed while choosing the file.");

    // 쓸 수 없게 되면 한 번만 알리고 더 묻지 않는다.
    shown = flow.script.shown;
    REQUIRE(flow.import->ImportCustomLods() && flow.Pick("Other.trock"));
    scene.boxDoc->SetReadOnly(true);
    flow.modal->RunAll();
    CHECK(flow.script.shown == shown + 1 && flow.modal->Count() == 0 && flow.window.errors == 6u &&
          flow.window.message.View() == "Failed to import LOD2: InvalidArgument.");
    CHECK(flow.ImportAll() == ErrorCode::InvalidArgument && flow.window.errors == 7u);
    scene.boxDoc->SetReadOnly(false);

    // 묻는 동안 창 내용을 놓으면 끝이다.
    notices = flow.window.notices;
    REQUIRE(flow.import->ImportCustomLods());
    flow.import->Release();
    flow.modal->RunAll();
    CHECK(flow.modal->Count() == 0 && flow.window.notices == notices && flow.window.errors == 7u);
    auto released = flow.import->ImportCustomLods();
    CHECK(!released && released.Error() == ErrorCode::NotReady);
}

// 스킨 메시: 따로 넣은 LOD만 다시 가져온다. 기본 메시와 함께 온 LOD와 다른 LOD를 줄여 만드는 LOD는
// 원본이 있어도 건너뛴다.
TEST(MeshLodImportFlow_SkeletalCustomLods) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Skeletal);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    // 장면의 LOD 1·2는 기본 메시와 함께 온 것으로 두고 셋을 더한다.
    REQUIRE(scene.EditBody(LodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].importedWithBase = true;
        mesh.sourceLods[2].importedWithBase = true;
    }));
    REQUIRE(flow.Import(3) == ErrorCode::None && flow.Import(4) == ErrorCode::None &&
            flow.Import(5) == ErrorCode::None && flow.Lods() == 6u);
    REQUIRE(scene.EditBody(LodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[4].reduction.percentTriangles = 0.5f;
        mesh.sourceLods[4].reduction.baseLod = 0;
        mesh.sourceLods[5].importedWithBase = true;
    }));
    const int shown = flow.script.shown;
    const uint32 notices = flow.window.notices;
    const usize undos = flow.History().UndoCount();
    CHECK(flow.ImportAll() == ErrorCode::None);
    CHECK(flow.script.shown == shown && flow.History().UndoCount() == undos + 1 &&
          flow.History().NextUndoTitle() == StringView("Import LOD 3"));
    CHECK(flow.window.errors == 0u && flow.window.notices == notices + 1 &&
          flow.window.notice.View() == "Mesh for LOD 3 imported successfully!");
}

// 시작할 수 없는 것: LOD 0, 끝을 넘는 번호, 읽는 형식이 없음, 읽기 전용 문서, 열린 편집.
TEST(MeshLodImportFlow_Refusals) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    CHECK(flow.Import(0) == ErrorCode::InvalidArgument);
    CHECK(flow.Import(2) == ErrorCode::InvalidArgument);
    CHECK(flow.Import(StaticMeshMaxLods) == ErrorCode::InvalidArgument);
    scene.boxDoc->SetReadOnly(true);
    CHECK(!flow.import->CanImport() && flow.Import(1) == ErrorCode::InvalidArgument);
    scene.boxDoc->SetReadOnly(false);
    CHECK(flow.script.shown == 0);

    auto open = flow.History().Begin("Outside");
    REQUIRE(open);
    CHECK(flow.Import(1) == ErrorCode::None);
    // 파일은 물었지만 열린 편집 때문에 임포트하지 않는다.
    CHECK(flow.script.shown == 1 && flow.window.errors == 1u && flow.Lods() == 1u);
    REQUIRE(flow.History().End(open.Value()));

    // 경로를 바로 주는 입구도 번호 규칙이 같다.
    const String path = flow.files.PathOf(RockFile);
    CHECK(!flow.import->ImportFile(2, path.View()) && flow.Lods() == 1u);
    REQUIRE(flow.import->ImportFile(1, path.View()));
    CHECK(flow.Lods() == 2u && flow.script.shown == 1);

    Flow none(scene, MeshEditorKind::Static, false);
    REQUIRE(none.ready);
    CHECK(!none.import->CanImport() && none.Import(1) == ErrorCode::InvalidArgument);
    CHECK(none.ImportAll() == ErrorCode::InvalidArgument);
}

// 스킨 메시: 본이 맞는 파일은 LOD가 되고, 다른 뿌리 본이면 두 이름을 알리고 그대로다.
TEST(MeshLodImportFlow_SkeletalBones) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Skeletal);
    REQUIRE(flow.ready && flow.Put(RockFile, "stranger") && flow.Pick(RockFile));
    const usize undos = flow.History().UndoCount();
    const usize bulks = flow.BulkCount();
    CHECK(flow.Import(3) == ErrorCode::None);
    CHECK(flow.window.message.View() == "Failed to import LOD3: the root bone is 'spine' in the "
                                        "file but 'root' in the mesh.");
    CHECK(flow.Lods() == 3u && flow.Slots() == 3u && flow.History().UndoCount() == undos &&
          flow.BulkCount() == bulks);

    REQUIRE(flow.Put(RockFile, "rock"));
    CHECK(flow.Import(3) == ErrorCode::None);
    CHECK(flow.Lods() == 4u && flow.Slots() == 4u && flow.History().UndoCount() == undos + 1);
    CHECK(flow.window.notices == 1u);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(flow.Lods() == 3u && flow.Slots() == 3u);
}

// LOD Import 콤보: 늘 첫 항목을 보이고, 있는 LOD는 Reimport, 다음 하나는 Import다. 행을 다시 지은
// 뒤의 옛 메뉴는 아무 일도 하지 않는다.
TEST(MeshLodImportFlow_ComboRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    FlowRows rows(flow);
    REQUIRE(rows.ready);
    REQUIRE(rows.SettingsKey("LODImport") != 0u && rows.RowEnabled(rows.SettingsKey("LODImport")));
    CHECK(rows.KeyOf(0, "SourceImportFilename") == 0u);
    {
        SharedPtr<ui::Element> cell = rows.Cell(rows.SettingsKey("LODImport"));
        ui::ComboButton* combo = FindCombo(cell.Get(), "LOD 0");
        REQUIRE(combo != nullptr);
        MenuBench bench(scene.allocator, cell);
        REQUIRE(bench.Open(*combo));
        CHECK(bench.Row(*combo, "LOD 0") != nullptr);
        CHECK(bench.Row(*combo, "Reimport LOD Level 1") == nullptr);
        CHECK(bench.Row(*combo, "Import LOD Level 2") == nullptr);
        ui::MenuRow* add = bench.Row(*combo, "Import LOD Level 1");
        REQUIRE(add != nullptr);
        add->Invoke();
        flow.modal->RunAll();
    }

    rows.view->FlushPending();
    REQUIRE(flow.Lods() == 2u);
    CHECK(rows.KeyOf(1, "SourceImportFilename") != 0u);
    SharedPtr<ui::Element> cell = rows.Cell(rows.SettingsKey("LODImport"));
    ui::ComboButton* combo = FindCombo(cell.Get(), "LOD 0");
    REQUIRE(combo != nullptr);
    MenuBench bench(scene.allocator, cell);
    REQUIRE(bench.Open(*combo));
    CHECK(bench.Row(*combo, "Import LOD Level 2") != nullptr);
    ui::MenuRow* again = bench.Row(*combo, "Reimport LOD Level 1");
    REQUIRE(again != nullptr);

    // 메뉴가 열린 채 LOD가 사라졌다 생기면 번호가 다른 LOD일 수 있다.
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    REQUIRE(scene.commands.Redo(scene.Header(scene.boxDoc)).IsSuccess());
    const uint32 notices = flow.window.notices;
    again->Invoke();
    flow.modal->RunAll();
    CHECK(flow.window.notices == notices && flow.window.errors == 0u);
}

// LOD 그룹이 만드는 LOD를 파일로 바꾸려 하면 묻는다. Cancel이면 그대로이고, OK면 그룹을 떼고
// 임포트한다. 그룹의 LOD 뒤에 더하는 것은 묻지 않는다.
TEST(MeshLodImportFlow_LodGroupQuestion) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1) && SetGroupName(scene, "SmallProp"));
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    FlowRows rows(flow);
    REQUIRE(rows.ready);
    LodGroupQuestion question(rows);
    const auto choose = [&](StringView entry) noexcept {
        SharedPtr<ui::Element> cell = rows.Cell(rows.SettingsKey("LODImport"));
        ui::ComboButton* combo = FindCombo(cell.Get(), "LOD 0");
        MenuBench bench(scene.allocator, cell);
        ui::MenuRow* row =
            combo != nullptr && bench.Open(*combo) ? bench.Row(*combo, entry) : nullptr;
        if (row != nullptr) {
            row->Invoke();
        }

        return row != nullptr;
    };
    const auto group = [&](StringView name) noexcept {
        const Name expected = scene.Intern(name);
        return scene.ReadBox(
            [&](const StaticMesh& mesh) noexcept { return mesh.lodGroup == expected; });
    };

    REQUIRE(choose("Reimport LOD Level 1"));
    REQUIRE(question.asked == 1u);
    CHECK(ShowsAs(question.shown,
                  "This static mesh uses the LOD group \"SmallProp\", which controls LOD 1. "
                  "Continuing resets the LOD group to None and imports the selected file."));
    question.Answer(false);
    CHECK(flow.modal->Count() == 0u && flow.script.shown == 0 && group("SmallProp"));

    // 새 LOD 2는 그룹(LOD 0·1) 밖이다.
    REQUIRE(choose("Import LOD Level 2"));
    flow.modal->RunAll();
    CHECK(question.asked == 1u && flow.Lods() == 3u && group("SmallProp"));
    rows.view->FlushPending();

    REQUIRE(choose("Reimport LOD Level 1"));
    REQUIRE(question.asked == 2u);
    question.Answer(true);
    flow.modal->RunAll();
    CHECK(group("") && flow.window.errors == 0u && flow.window.notices == 2u);
    CHECK(flow.script.shown == 2 && flow.Lods() == 3u);
}

// 파일 이름 칸: 절대 경로를 쓰면 기록만 바뀌고, 상대 경로는 거절해 되돌리고, 비우면 지운다. "…"은
// 파일을 물어 기록한다.
TEST(MeshLodImportFlow_SourceFileRow) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    REQUIRE(flow.Import(1) == ErrorCode::None);
    FlowRows rows(flow);
    REQUIRE(rows.ready);
    const usize undos = flow.History().UndoCount();
    const auto cellOf = [&]() noexcept { return rows.Cell(rows.KeyOf(1, "SourceImportFilename")); };
    SharedPtr<ui::Element> cell = cellOf();
    ui::EditableTextBox* box = FindBox(cell.Get());
    REQUIRE(box != nullptr);
    CHECK(box->Editor().GetText() == flow.files.PathOf(RockFile).View());

    // 고치지 않은 확정은 기록이 없다.
    REQUIRE(TypeText(*box, flow.files.PathOf(RockFile).View()));
    CHECK(flow.History().UndoCount() == undos);
    WarningCapture logs;
    REQUIRE(TypeText(*box, "Relative/Rock.trock"));
    CHECK(logs.Take() == 1u && flow.History().UndoCount() == undos);
    CHECK(box->Editor().GetText() == flow.files.PathOf(RockFile).View());

    REQUIRE(TypeText(*box, flow.files.PathOf("Later.trock").View()));
    CHECK(flow.History().UndoCount() == undos + 1);
    CHECK(flow.History().NextUndoTitle() == StringView("Set Source Import Filename"));
    String source(scene.allocator);
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(source.View() == flow.files.PathOf("Later.trock").View());

    // 다시 짓기 전의 칸은 쓰지 않는다.
    REQUIRE(TypeText(*box, flow.files.PathOf("Stale.trock").View()));
    CHECK(flow.History().UndoCount() == undos + 1);

    rows.view->FlushPending();
    cell = cellOf();
    ui::Button* browse = FindButton(cell.Get(), "...");
    REQUIRE(browse != nullptr);
    CHECK(TipShows(browse, "Choose a source import file"));
    Press(*browse);
    flow.modal->RunAll();
    CHECK(flow.script.title.View() == "Source import file picker...");
    CHECK(flow.History().UndoCount() == undos + 2);
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(source.View() == flow.files.PathOf(RockFile).View());

    rows.view->FlushPending();
    cell = cellOf();
    box = FindBox(cell.Get());
    REQUIRE(box != nullptr && TypeText(*box, ""));
    REQUIRE(flow.import->SourceFile(1, source));
    CHECK(source.View().IsEmpty() && flow.History().UndoCount() == undos + 3);
    CHECK(flow.Lods() == 2u);
}

// 스킨 메시 단추: 기록이 없으면 Reimport가 꺼지고, 새 파일로 넣으면 켜져 그 파일을 다시 읽는다.
TEST(MeshLodImportFlow_SkeletalButtons) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Skeletal);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    FlowRows rows(flow);
    REQUIRE(rows.ready);
    REQUIRE(rows.SettingsKey("LODImport") != 0u);
    SharedPtr<ui::Element> combo = rows.Cell(rows.SettingsKey("LODImport"));
    CHECK(FindCombo(combo.Get(), "Base LOD") != nullptr);
    CHECK(rows.CategoryOf("Clothing") == 0u);

    SharedPtr<ui::Element> cell = rows.Cell(rows.KeyOf(1, "LODButtons"));
    ui::Button* recorded = FindButton(cell.Get(), "Reimport");
    ui::Button* chosen = FindButton(cell.Get(), "Reimport (New File)");
    REQUIRE(recorded != nullptr && chosen != nullptr);
    CHECK(!recorded->IsEnabled() && TipShows(recorded, "No source file available for reimport"));
    CHECK(chosen->IsEnabled() && TipShows(chosen, "Choose a new file to reimport over LOD 1"));
    Press(*chosen);
    flow.modal->RunAll();
    CHECK(flow.script.shown == 1 && flow.window.notices == 1u && flow.window.errors == 0u);

    rows.view->FlushPending();
    cell = rows.Cell(rows.KeyOf(1, "LODButtons"));
    recorded = FindButton(cell.Get(), "Reimport");
    REQUIRE(recorded != nullptr && recorded->IsEnabled() && recorded->HasToolTip());
    Press(*recorded);
    flow.modal->RunAll();
    CHECK(flow.script.shown == 1 && flow.window.notices == 2u);
}

// 메시 도구의 변경을 먼저 적용하지 못하면 임포트하지 않고 까닭을 알린다.
TEST(MeshLodImportFlow_MeshEditsComeFirst) {
    SystemAllocator allocator;
    mesh_editor_extension_test::MeshEditGate gate(allocator);
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, MeshEditorKind::Static, true, nullptr, &gate.extensions);
    REQUIRE(flow.ready && flow.Put(RockFile, "rock") && flow.Pick(RockFile));
    const usize lods = flow.Lods();
    (void)flow.Import(1);
    CHECK(gate.calls == 1u && flow.Lods() == lods && flow.window.errors == 1u &&
          flow.window.notices == 0u);
    gate.error = ErrorCode::None;
    CHECK(flow.Import(1) == ErrorCode::None);
    CHECK(gate.calls == 2u && flow.Lods() == lods + 1u && flow.window.errors == 1u);
}

} // namespace mesh_lod_import_flow_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
