#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditTarget.h"
#include "../Private/MeshFileImport.h"
#include "../Private/MeshLodImport.h"
#include "../Private/Morphs/MorphTargetEdits.h"
#include "../Private/Morphs/MorphTargetImport.h"
#include "MeshEditorExtensionTestSupport.h"
#include "MeshImportFlowTestSupport.h"
#include "MorphTargetTestSupport.h"

#include <Base/InitializerList.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

// morph target을 파일로 넣는 흐름과 단추·메뉴·행의 시험이다(Docs/Design/MeshEditor 17.10절 MX9f3):
// 이름, 기록, 실행 취소, 묻기와 취소, 여럿을 하나씩 다시 읽기, 토폴로지 거절, 메뉴의 조건, LOD를
// 다시 임포트할 때 남는 것과 빠지는 것.
namespace morph_target_import_flow_tests_file {

using namespace mesh_import_flow_test;
using namespace morph_target_test;
using editor::AssetReimportMode;
using editor::MeshLodImport;
using editor::MorphTargetImport;

namespace {

constexpr StringView ShapeExtensions[] = {"trock"};
constexpr StringView SmileFile = "Smile.trock";
constexpr StringView FrownFile = "Frown.trock";
constexpr StringView OtherFile = "Other.trock";
constexpr StringView ByFile = "(Imported by File)";

// 시험 형식의 읽는 함수다. Body와 같은 두 삼각형이고, 파일 글이 다른 점이다: "up"은 정점 3을 위로
// 옮긴 것, "wide"는 정점 1을 옮긴 것, "same"은 같은 것, "extra"는 쓰지 않는 정점이 하나 더 있는 것,
// "turned"는 첫 삼각형이 다른 정점에서 시작하는 것, "broken"은 읽기 실패다. 스킨으로 읽으면 본
// "root"에 붙는다.
Result<void> ReadShape(Span<const AssetImportSource> sources,
                       mesh_import::InterchangeMesh& out) noexcept {
    const StringView text(reinterpret_cast<const char*>(sources[0].bytes.Data()),
                          sources[0].bytes.Size());
    if (text == "broken") {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const Vec3 points[] = {Vec3(0, 0, 0), Vec3(text == "wide" ? 150.0f : 100.0f, 0, 0),
                           Vec3(0, 100, 0), Vec3(0, 0, text == "up" ? 160.0f : 100.0f),
                           Vec3(50, 50, 50)};
    const uint32 flat[] = {0, 1, 2};
    const uint32 turned[] = {1, 2, 0};
    const uint32 upright[] = {0, 1, 3};
    const PolygonSpec polygons[] = {{Span<const uint32>(text == "turned" ? turned : flat, 3), 0},
                                    {Span<const uint32>(upright, 3), 1}};
    const StringView groups[] = {"Red", "Green"};
    const uint32 vertices = text == "extra" ? 5 : 4;
    if (!BuildPolygonMesh(out.source, Span<const Vec3>(points, vertices), polygons, 2, false) ||
        !SlotNames(out.source, groups)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!out.skinned) {
        return Result<void>::Success();
    }

    if (auto bone = out.AddBone("root", NoParentBone, Mat4d::Identity()); !bone) {
        return bone;
    }

    auto weights = out.source.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                           MeshValueType::BoneInfluences, 1);
    if (!weights) {
        return Result<void>::Failure(weights.Error());
    }

    const BoneInfluence influence{0, BoneWeightTotal};
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        if (auto set = out.source.SetInfluences(weights.Value(), vertex,
                                                Span<const BoneInfluence>(&influence, 1));
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// 탭을 창에 붙이고 파일 물음의 대역을 단 자리다. Body에는 morph가 없다.
struct ImportBench {
    explicit ImportBench(bool withReaders = true,
                         editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : generic(scene.allocator), readers(scene.allocator), app(scene.allocator),
          script(scene.allocator), window(scene.allocator, "Import Morph Target"), files(scene),
          tools(scene.allocator) {
        app.SetClock(clock.Function());
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto service = SharedPtr<QueuedSystemModal>::TryMake(scene.allocator, scene.allocator);
        if (!settings.ready || !scene.ready || !generic.ready || !root || !service ||
            !readers.Add({.name = "Shape", .extensions = ShapeExtensions, .read = &ReadShape})) {
            return;
        }

        modal = service.Value();
        if (!app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)) ||
            !tools.Start({.document = scene.bodyDoc,
                          .mesh = scene.body,
                          .assets = &scene.assets.session,
                          .commands = &generic.commands,
                          .editCommands = &scene.commands,
                          .readers = withReaders ? &readers : nullptr,
                          .window = &window,
                          .shaper = scene.shaper,
                          .extensions = extensions,
                          .platform = {.readClipboardText = &ReadTestClipboard,
                                       .writeClipboardText = &WriteTestClipboard}})) {
            return;
        }

        tools.Import()->SetElement(SharedPtr<ui::Element>(root.Value()));
        tools.Import()->SetPresenter(script.Presenter());
        auto content = tools.Tab()->Content();
        ready = content && root.Value()->TryAddChild(content.Value()).IsOk();
        if (ready) {
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~ImportBench() noexcept {
        app.SetRoot({});
        tools.Release();
        app.Shutdown();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(MorphWindow, {}), SectionTestDpi));
        }
    }

    // 묻는 것마다 answers의 파일을 차례로 고른다(빈 이름은 취소, 모자라면 마지막 답).
    void Answer(Span<const StringView> answers) noexcept {
        for (usize at = 0; modal->Count() != 0; ++at) {
            CHECK(!tools.Import()->CanImport());
            CHECK(!answers.IsEmpty());
            CHECK(answers.IsEmpty() ||
                  files.Pick(script, answers[at < answers.Size() ? at : answers.Size() - 1]));
            modal->RunAll();
        }

        Frames();
    }

    // 단추를 눌러 name의 파일을 새 morph로 넣는다.
    bool ImportNew(StringView name, StringView text) noexcept {
        if (!files.Put(name, text)) {
            return false;
        }

        Click(*Panel().ImportButton());
        const bool asked = modal->Count() == 1;
        Answer(Span<const StringView>(&name, 1));
        return asked;
    }

    // targets를 LOD lod에 넣는다. 묻는 것은 answers로 답한다.
    ErrorCode Import(Span<const StringView> targets, uint32 lod, AssetReimportMode mode,
                     Span<const StringView> answers = {}) noexcept {
        Array<Name> names(scene.allocator);
        for (const StringView target : targets) {
            CHECK(names.TryPushBack(scene.Intern(target)));
        }

        const Array<Name>& list = names;
        const auto started = tools.Import()->Import(list.View(), lod, mode);
        Answer(answers);
        return started ? ErrorCode::None : started.Error();
    }

    editor::MorphTargetPanel& Panel() noexcept {
        return *tools.Tab()->Panel();
    }

    MorphTargetList& List() noexcept {
        return *Panel().List();
    }

    MorphTargetRow* Row(StringView name) noexcept {
        return List().FindRow(scene.Intern(name));
    }

    bool Suffixed(StringView name, StringView suffix) noexcept {
        const MorphTargetRow* const row = Row(name);
        return row != nullptr && ShowsAs(row->Suffix()->BoundText(), suffix);
    }

    void Click(const ui::Element& element,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        const Vec2 at = MorphBench::PointOf(element);
        for (const ui::PointerEventType type :
             {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer({.type = type, .position = at, .button = button}));
        }
    }

    bool Pick(Span<const StringView> names) noexcept {
        List().List()->ClearSelection();
        bool picked = true;
        for (const StringView name : names) {
            const MorphTargetRow* const row = Row(name);
            picked = picked && row != nullptr &&
                     List().List()->SetItemSelection(row->Item().key, true).IsOk();
        }

        Frames();
        return picked;
    }

    // 고른 것이 name 하나인지다.
    bool Picked(StringView name) noexcept {
        Array<Name> selected(scene.allocator);
        CHECK(List().CollectSelected(selected));
        return selected.Size() == 1 && selected[0] == scene.Intern(name);
    }

    static ui::MenuRow* Entry(const ui::MenuAnchor& anchor, StringView text) noexcept {
        return FindPart<ui::MenuRow>(anchor.MenuContent(), [text](const ui::MenuRow& row) noexcept {
            return row.LabelText() == text;
        });
    }

    // 고른 행의 문맥 메뉴에서 하위 메뉴 menu를 연다. 없으면 null이다.
    ui::MenuRow* OpenLod(StringView name, StringView menu) noexcept {
        ui::MenuAnchor& anchor = *List().ContextMenu();
        if (!anchor.IsOpen()) {
            Click(*Row(name), input::MouseButton::Right);
            Frames();
        }

        ui::MenuRow* const parent = anchor.IsOpen() ? Entry(anchor, menu) : nullptr;
        if (parent == nullptr || !parent->OpenSubMenuFocused(SectionTestUser)) {
            return nullptr;
        }

        Frames();
        return parent;
    }

    // 하위 메뉴 menu의 항목이 entries뿐인지다. 비었으면 그 하위 메뉴가 없어야 한다.
    bool Offers(StringView name, StringView menu, Span<const StringView> entries) noexcept {
        constexpr StringView All[] = {"Import", "Reimport", "Reimport With New File"};
        const ui::MenuRow* const parent = OpenLod(name, menu);
        bool same = (parent != nullptr) == !entries.IsEmpty();
        for (const StringView entry : All) {
            bool expected = false;
            for (const StringView text : entries) {
                expected = expected || text == entry;
            }

            const ui::MenuRow* const found = parent != nullptr ? Entry(*parent, entry) : nullptr;
            same = same && (found != nullptr) == expected && (!expected || found->IsEnabled());
        }

        List().ContextMenu()->Close();
        Frames();
        return same;
    }

    bool Invoke(StringView name, StringView menu, StringView entry) noexcept {
        const ui::MenuRow* const parent = OpenLod(name, menu);
        ui::MenuRow* const found = parent != nullptr ? Entry(*parent, entry) : nullptr;
        if (found == nullptr || !found->IsEnabled()) {
            return false;
        }

        found->Invoke();
        List().ContextMenu()->Close();
        Frames();
        return true;
    }

    // LOD lod에 기록된 target의 파일이 name인지다. 빈 이름은 기록 없음이다.
    bool Records(StringView target, uint32 lod, StringView name) noexcept {
        const editor::MorphTargetFile* const file =
            tools.State()->FindFile(scene.Intern(target), lod);
        return name.IsEmpty() ? file == nullptr
                              : file != nullptr && EndsWith(file->path.View(), name);
    }

    // LOD lod의 원본에서 target이 정점 vertex를 옮기는 만큼이다. target이 없으면 큰 값이다.
    Vec3 Delta(StringView target, uint32 lod, uint32 vertex) noexcept {
        const Vec3 none(-1.0e6f, 0, 0);
        editor::MeshEditTarget mesh;
        mesh.Set(MeshEditorKind::Skeletal, *scene.bodyDoc, scene.commands, scene.body);
        const MeshSourceData* from = nullptr;
        CHECK(mesh.Visit(false, editor::MeshVisitor::CreateLambda(
                                    [&from, lod](const editor::MeshView& view) noexcept {
                                        from = &view.skeletalMesh->sourceLods[lod].source;
                                        return Result<bool>::Success(false);
                                    })));
        MeshSource source(scene.allocator);
        String attribute(scene.allocator);
        if (from == nullptr || !mesh.LoadSource(*from, source) ||
            !attribute.TryAssign(MeshAttributeName::MorphPrefix) || !attribute.TryAppend(target)) {
            return none;
        }

        const uint32 index = source.FindAttribute(MeshElement::Vertex, attribute.View());
        return index != MeshNoAttribute ? source.SparseValue(index, vertex) : none;
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    MorphSettings settings;
    Scene scene;
    mesh_editor_window_test::GenericCommands generic;
    MeshFileReaderRegistry readers;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<QueuedSystemModal> modal;
    ScriptedFileDialog script;
    RecordingWindow window;
    SourceArt files;
    MeshMorphTools tools;
    bool ready = false;
};

// 같은 메시의 LOD 임포트다.
struct LodBench {
    explicit LodBench(ImportBench& bench) noexcept : window(bench.scene.allocator, "LOD Import") {
        auto made = SharedPtr<MeshLodImport>::TryMake(bench.scene.allocator, bench.scene.allocator);
        if (made) {
            import = made.Value();
            ready = import
                        ->Start({.kind = MeshEditorKind::Skeletal,
                                 .document = bench.scene.bodyDoc,
                                 .commands = &bench.scene.commands,
                                 .mesh = bench.scene.body,
                                 .assets = &bench.scene.assets.session,
                                 .readers = &bench.readers,
                                 .window = &window})
                        .IsOk();
        }
    }

    ~LodBench() noexcept {
        if (import) {
            import->Release();
        }
    }

    RecordingWindow window;
    SharedPtr<MeshLodImport> import;
    bool ready = false;
};

constexpr StringView Smile[] = {"Smile"};

} // namespace

// 단추는 파일을 묻고 그 이름의 morph를 LOD 0에 넣는다. 행을 고르고 기록하며, 실행 취소 하나다.
TEST(MorphTargetImportFlow_NewMorph) {
    ImportBench bench;
    REQUIRE(bench.ready);
    const usize undos = bench.History().UndoCount();
    const usize bulks = BulkCountOf(bench.scene, BodyId);
    CHECK(bench.Panel().ImportButton()->IsEnabled() && bench.List().RootCount() == 0);
    REQUIRE(bench.ImportNew(SmileFile, "up"));
    CHECK(bench.script.shown == 1 && !bench.script.multiple &&
          bench.script.title.View() == "Choose a file to import a morph target for LOD0");
    CHECK(bench.window.errors == 0u && bench.window.notices == 1u &&
          bench.window.notice.View() == "Morph target imported successfully!" &&
          bench.window.detail.View() == "");
    REQUIRE(bench.Suffixed("Smile", ByFile) && bench.Picked("Smile"));
    CHECK(bench.Row("Smile")->NameLabel()->HasToolTip());
    CHECK(bench.Records("Smile", 0, SmileFile) && bench.Records("Smile", 1, {}));
    CHECK(bench.Delta("Smile", 0, 3) == Vec3(0, 0, 60) &&
          bench.Delta("Smile", 0, 1) == Vec3(0, 0, 0));
    CHECK(bench.History().UndoCount() == undos + 1 &&
          bench.History().NextUndoTitle() == StringView("Import Morph Target"));
    CHECK(BulkCountOf(bench.scene, BodyId) > bulks);

    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    bench.Frames();
    CHECK(bench.List().RootCount() == 0 && bench.Records("Smile", 0, {}));
    REQUIRE(bench.scene.commands.Redo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    bench.Frames();
    CHECK(bench.Suffixed("Smile", ByFile) && bench.Delta("Smile", 0, 3) == Vec3(0, 0, 60));
}

// 같은 이름의 파일은 표기를 지키며 바꾸고, 찾는 글에 걸리지 않는 새 morph는 고르지 않는다.
TEST(MorphTargetImportFlow_SameNameAndSearch) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up"));
    REQUIRE(bench.ImportNew("SMILE.trock", "wide"));
    CHECK(bench.List().RootCount() == 1u && bench.window.notices == 2u);
    CHECK(ShowsAs(bench.Row("Smile")->NameLabel()->BoundText(), "Smile") &&
          bench.Delta("Smile", 0, 1) == Vec3(50, 0, 0) &&
          bench.Delta("Smile", 0, 3) == Vec3(0, 0, 0));

    REQUIRE(bench.List().SetSearchText("smi"));
    bench.Frames();
    REQUIRE(bench.ImportNew(FrownFile, "up"));
    CHECK(bench.List().RootCount() == 1u && bench.Row("Frown") == nullptr &&
          bench.Records("Frown", 0, FrownFile));
}

// 메뉴의 조건: 고른 수와, LOD마다 파일로 넣었는지.
TEST(MorphTargetImportFlow_LodMenus) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up") && bench.ImportNew(FrownFile, "wide"));
    constexpr StringView first[] = {"Import"};
    constexpr StringView again[] = {"Reimport", "Reimport With New File"};
    constexpr StringView many[] = {"Reimport"};
    constexpr StringView both[] = {"Smile", "Frown"};
    REQUIRE(bench.Pick(Smile));
    CHECK(bench.Offers("Smile", "LOD 0", again) && bench.Offers("Smile", "LOD 1", first) &&
          bench.Offers("Smile", "LOD 2", {}));

    // LOD 1에 처음 넣을 때는 묻는다.
    REQUIRE(bench.Invoke("Smile", "LOD 1", "Import") && bench.modal->Count() == 1u);
    constexpr StringView answer[] = {SmileFile};
    bench.Answer(answer);
    CHECK(bench.script.title.View() == "Choose a file to import a morph target for LOD1" &&
          bench.Records("Smile", 1, SmileFile) && bench.Delta("Smile", 1, 3) == Vec3(0, 0, 60));
    CHECK(bench.Offers("Smile", "LOD 1", again));

    REQUIRE(bench.Pick(both));
    CHECK(bench.Offers("Smile", "LOD 0", many) && bench.Offers("Smile", "LOD 1", {}));

    // 읽기 전용이면 항목과 단추가 꺼진다.
    bench.scene.bodyDoc->SetReadOnly(true);
    bench.Frames();
    CHECK(!bench.Panel().ImportButton()->IsEnabled() &&
          !bench.Invoke("Smile", "LOD 0", "Reimport"));
}

// 다시 읽기는 기록된 파일을 하나씩 읽고, 없는 파일만 묻는다. 알림은 끝에 한 번이다.
TEST(MorphTargetImportFlow_Reimport) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up") && bench.ImportNew(FrownFile, "wide"));
    constexpr StringView both[] = {"Smile", "Frown"};
    const usize undos = bench.History().UndoCount();
    REQUIRE(bench.files.Put(SmileFile, "wide") && bench.files.Put(FrownFile, "up"));
    CHECK(bench.Import(both, 0, AssetReimportMode::Recorded) == ErrorCode::None);
    CHECK(bench.script.shown == 2 && bench.window.notices == 3u && bench.window.errors == 0u &&
          bench.History().UndoCount() == undos + 2);
    CHECK(bench.Delta("Smile", 0, 1) == Vec3(50, 0, 0) &&
          bench.Delta("Frown", 0, 3) == Vec3(0, 0, 60));

    // 없는 파일은 묻고, 취소하면 다음 것을 한다.
    REQUIRE(bench.files.Remove(SmileFile) && bench.files.Put(FrownFile, "wide"));
    constexpr StringView cancel[] = {""};
    CHECK(bench.Import(both, 0, AssetReimportMode::Recorded, cancel) == ErrorCode::None);
    CHECK(bench.script.shown == 3 && bench.window.notices == 4u &&
          bench.History().UndoCount() == undos + 3 &&
          EndsWith(bench.script.directory.View(), "SourceArt"));
    CHECK(bench.Delta("Frown", 0, 1) == Vec3(50, 0, 0));

    // 새 파일로 다시 읽으면 기록이 바뀌고 이름은 그대로다.
    REQUIRE(bench.files.Put(OtherFile, "up"));
    constexpr StringView other[] = {OtherFile};
    CHECK(bench.Import(Smile, 0, AssetReimportMode::NewFile, other) == ErrorCode::None);
    CHECK(bench.Records("Smile", 0, OtherFile) && bench.List().RootCount() == 2u &&
          bench.Delta("Smile", 0, 3) == Vec3(0, 0, 60));
}

// 다른 토폴로지와 읽을 수 없는 파일, 이름이 될 수 없는 파일은 메시를 그대로 두고 까닭을 모아
// 알린다. 같은 형상은 넣고 경고한다.
TEST(MorphTargetImportFlow_BadFiles) {
    ImportBench bench;
    REQUIRE(bench.ready);
    const usize undos = bench.History().UndoCount();
    const usize bulks = BulkCountOf(bench.scene, BodyId);
    for (const StringView text : {StringView("extra"), StringView("turned")}) {
        REQUIRE(bench.ImportNew(SmileFile, text));
        CHECK(bench.window.message.View() ==
              "Failed to import the morph target 'Smile' for LOD0: the file must have the same "
              "topology as LOD 0.");
    }

    REQUIRE(bench.ImportNew(SmileFile, "broken"));
    CHECK(bench.window.errors == 3u);
    REQUIRE(bench.ImportNew("None.trock", "up"));
    CHECK(bench.window.errors == 4u &&
          bench.window.message.View() == "Failed to import a morph target for LOD0: the file name "
                                         "cannot be used as a morph target name.");
    CHECK(bench.window.notices == 0u && bench.History().UndoCount() == undos &&
          BulkCountOf(bench.scene, BodyId) == bulks && bench.List().RootCount() == 0);

    REQUIRE(bench.ImportNew(SmileFile, "same"));
    CHECK(bench.window.errors == 4u && bench.window.notices == 1u && bench.window.logLink &&
          bench.window.detail.View() == "1 warning. See the log." &&
          bench.Suffixed("Smile", ByFile));

    // 여럿이 실패하면 창 하나에 줄마다 모인다.
    REQUIRE(bench.ImportNew(FrownFile, "up"));
    constexpr StringView both[] = {"Smile", "Frown"};
    REQUIRE(bench.files.Put(SmileFile, "extra") && bench.files.Put(FrownFile, "extra"));
    CHECK(bench.Import(both, 0, AssetReimportMode::Recorded) == ErrorCode::None);
    CHECK(bench.window.errors == 5u && bench.window.notices == 2u &&
          bench.window.message.View().Contains("'Smile'") &&
          bench.window.message.View().Contains("'Frown'"));
}

// 실패가 많아도 창의 글에 모두 나온다(글의 깊이가 푸는 상한을 넘지 않는다).
TEST(MorphTargetImportFlow_ManyFailures) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up"));
    REQUIRE(bench.files.Put(SmileFile, "extra"));
    Array<StringView> targets(bench.scene.allocator);
    for (uint32 at = 0; at < 100; ++at) {
        REQUIRE(targets.TryPushBack("Smile"));
    }

    const Array<StringView>& all = targets;
    CHECK(bench.Import(all.View(), 0, AssetReimportMode::Recorded) == ErrorCode::None);
    usize lines = 1;
    for (const char character : bench.window.message.View()) {
        lines += character == '\n' ? 1 : 0;
    }

    CHECK(bench.window.errors == 1u && lines == 100u &&
          !bench.window.message.View().Contains("{Line"));
}

// 시작할 수 없는 때와, 묻는 동안 바뀐 것.
TEST(MorphTargetImportFlow_Refusals) {
    ImportBench bench;
    REQUIRE(bench.ready);
    MorphTargetImport& import = *bench.tools.Import();
    constexpr StringView smile[] = {SmileFile};
    REQUIRE(bench.files.Put(SmileFile, "up"));

    // 원본이 없는 LOD에는 넣을 수 없다.
    CHECK(import.Import({}, 2, AssetReimportMode::NewFile));
    bench.Answer(smile);
    CHECK(bench.window.errors == 1u && bench.window.message.View() ==
                                           "Failed to import the morph target 'Smile' for LOD2: "
                                           "LOD 2 of the mesh has no source geometry.");

    // 묻는 동안에는 다시 시작하지 못하고, 단추가 꺼진다.
    CHECK(import.Import({}, 0, AssetReimportMode::NewFile));
    CHECK(import.IsBusy() &&
          import.Import({}, 0, AssetReimportMode::NewFile).Error() == ErrorCode::Busy);
    bench.Frames();
    CHECK(!bench.Panel().ImportButton()->IsEnabled());

    // 고르는 동안 읽기 전용이 되었다.
    bench.script.whileOpen = Delegate<void()>::CreateLambda(
        [&bench]() noexcept { bench.scene.bodyDoc->SetReadOnly(true); });
    bench.Answer(smile);
    CHECK(bench.window.errors == 2u && bench.List().RootCount() == 0 && !import.IsBusy());
    CHECK(import.Import({}, 0, AssetReimportMode::NewFile).Error() == ErrorCode::InvalidArgument);
    bench.scene.bodyDoc->SetReadOnly(false);
    bench.script.whileOpen = {};

    // 열린 물음의 결과는 놓은 뒤 버린다.
    CHECK(import.Import({}, 0, AssetReimportMode::NewFile));
    REQUIRE(bench.files.Pick(bench.script, SmileFile));
    const SharedPtr<MorphTargetImport> kept = bench.tools.Import();
    const usize undos = bench.History().UndoCount();
    bench.tools.Release();
    bench.modal->RunAll();
    CHECK(bench.History().UndoCount() == undos && bench.window.errors == 2u && !kept->IsBusy() &&
          kept->Import({}, 0, AssetReimportMode::NewFile).Error() == ErrorCode::NotReady);
}

// 읽을 형식이 없는 창에서는 단추가 꺼진다.
TEST(MorphTargetImportFlow_NoReaders) {
    ImportBench bench(false);
    REQUIRE(bench.ready);
    CHECK(!bench.Panel().ImportButton()->IsEnabled() && !bench.tools.Import()->CanImport());
}

// LOD를 다시 임포트하면 토폴로지가 같을 때만 파일로 넣은 morph가 남는다.
TEST(MorphTargetImportFlow_LodImportCarries) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up"));
    constexpr StringView smile[] = {SmileFile};
    REQUIRE(bench.Import(Smile, 1, AssetReimportMode::NewFile, smile) == ErrorCode::None);
    LodBench lods(bench);
    const RecordingWindow& window = lods.window;
    REQUIRE(lods.ready && bench.files.Put(OtherFile, "wide"));
    CHECK(lods.import->ImportFile(1, bench.files.PathOf(OtherFile).View()));
    CHECK(window.errors == 0u && window.notices == 1u && window.detail.View() == "" &&
          bench.Records("Smile", 1, SmileFile) && bench.Delta("Smile", 1, 3) == Vec3(0, 0, 60));

    REQUIRE(bench.files.Put(OtherFile, "extra"));
    CHECK(lods.import->ImportFile(1, bench.files.PathOf(OtherFile).View()));
    CHECK(window.errors == 0u && window.detail.View() == "1 warning. See the log." &&
          bench.Records("Smile", 1, {}) && bench.Records("Smile", 0, SmileFile));
}

// 구운 원본만 있는 LOD에 넣은 morph도 옮긴다. 넣을 때와 옮길 때 같은 원본을 본다.
TEST(MorphTargetImportFlow_LodImportCarriesFromBaked) {
    ImportBench bench;
    REQUIRE(bench.ready && bench.ImportNew(SmileFile, "up"));
    editor::MeshEditTarget mesh;
    mesh.Set(MeshEditorKind::Skeletal, *bench.scene.bodyDoc, bench.scene.commands,
             bench.scene.body);
    REQUIRE(mesh.Visit(true, editor::MeshVisitor::CreateLambda(
                                 [&](const editor::MeshView& view) noexcept -> Result<bool> {
                                     SkeletalMeshSourceLod& lod = view.skeletalMesh->sourceLods[1];
                                     lod.bakedSource = Move(lod.source);
                                     lod.hasBakedSource = true;
                                     lod.source =
                                         MeshSourceData(bench.scene.Registry().ObjectAllocator());
                                     lod.hasSource = false;
                                     return Result<bool>::Success(true);
                                 })));
    constexpr StringView smile[] = {SmileFile};
    REQUIRE(bench.Import(Smile, 1, AssetReimportMode::NewFile, smile) == ErrorCode::None);
    REQUIRE(bench.Records("Smile", 1, SmileFile));
    LodBench lods(bench);
    REQUIRE(lods.ready && bench.files.Put(OtherFile, "wide"));
    CHECK(lods.import->ImportFile(1, bench.files.PathOf(OtherFile).View()));
    CHECK(lods.window.errors == 0u && lods.window.detail.View() == "" &&
          bench.Records("Smile", 1, SmileFile) && bench.Delta("Smile", 1, 3) == Vec3(0, 0, 60));
}

// 메시 도구의 변경을 먼저 적용하지 못하면 임포트하지 않고 까닭을 알린다.
TEST(MorphTargetImportFlow_MeshEditsComeFirst) {
    SystemAllocator allocator;
    mesh_editor_extension_test::MeshEditGate gate(allocator);
    ImportBench bench(true, &gate.extensions);
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportNew(SmileFile, "up"));
    CHECK(gate.calls == 1u && bench.List().RootCount() == 0u && bench.window.errors == 1u);
    gate.error = ErrorCode::None;
    REQUIRE(bench.ImportNew(SmileFile, "up"));
    CHECK(gate.calls == 2u && bench.List().RootCount() == 1u && bench.window.errors == 1u);
}

} // namespace morph_target_import_flow_tests_file

#endif
