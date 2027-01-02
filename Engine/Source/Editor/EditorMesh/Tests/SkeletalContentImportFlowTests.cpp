#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/SkeletalContentImport.h"
#include "MeshEditorExtensionTestSupport.h"
#include "MeshImportFlowTestSupport.h"

#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/MorphShapeImport.h>
#include <MeshTools/Import/MorphTargetImport.h>

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetImporter.h>
#include <Core/Memory/SystemAllocator.h>

// 스킨 메시의 형상만, 또는 본과 가중치만 다시 읽는 흐름의 시험이다(Docs/Design/MeshEditor 11.4절):
// 내용마다 다른 파일의 기록, 기본 원본의 파일, 물음과 취소, 실패하면 메시·실행 취소 기록·bulk가
// 그대로, 실행 취소와 다시 하기, 스켈레톤을 함께 고치기, 끝 알림, 할당 실패.
namespace skeletal_content_import_flow_tests_file {

using namespace mesh_import_flow_test;
using editor::AssetReimportMode;
using editor::SkeletalContentImport;

namespace {

constexpr StringView RockExtensions[] = {"trock"};
constexpr StringView MainName = "Main.trock";
constexpr StringView ShapeName = "Shape.trock";
constexpr StringView SkinName = "Skin.trock";
constexpr uint64 SkeletonId = 7391;

StringView TextOf(const AssetImportSource& source) noexcept {
    return StringView(reinterpret_cast<const char*>(source.bytes.Data()), source.bytes.Size());
}

// "plain"으로 시작하는 파일에는 스킨이 없다.
Result<bool> InspectRock(const AssetImportSource& source, AssetImportInspection&) noexcept {
    const StringView text = TextOf(source);
    return text == "unknown" ? Result<bool>::Failure(ErrorCode::CorruptData)
                             : Result<bool>::Success(!text.StartsWith("plain"));
}

// 시험 형식의 읽는 함수다. 파일 글이 종류다: "broken"은 실패, "empty"는 삼각형 없음, "plain"은 스킨
// 없는 삼각형 둘(묶음 Red·Blue), "plain far"는 멀리 떨어진 삼각형 하나를 더한 것, "boneless"는 본
// 없음, "weightless"는 가중치 없음, "other"는 뿌리 이름이 "spine", "grown"은 뿌리 아래 "hand"에
// 붙은 것, "crowded"는 본이 상한을 넘은 것, 그 밖은 "root"에 붙은 것이다. 스킨이 있는 파일은
// 스킨으로만, 없는 파일은 스킨 없이만 읽힌다.
Result<void> ReadRock(Span<const AssetImportSource> sources,
                      mesh_import::InterchangeMesh& out) noexcept {
    const StringView text = TextOf(sources[0]);
    if (text == "broken" || out.skinned == text.StartsWith("plain")) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const bool grown = text == "grown";
    if (out.skinned && text != "boneless") {
        auto added = out.AddBone(text == "other" ? StringView("spine") : StringView("root"),
                                 NoParentBone, Mat4d::Identity());
        if (added && grown) {
            added = out.AddBone("hand", 0, Mat4d::Identity());
        }

        for (uint32 bone = 0; added && text == "crowded" && bone < MeshMaxBones; ++bone) {
            added = out.AddBone("extra", 0, Mat4d::Identity());
        }

        if (!added) {
            return added;
        }
    }

    if (text == "empty") {
        return Result<void>::Success();
    }

    const bool far = text == "plain far";
    const Vec3 points[] = {Vec3(0, 0, 0),    Vec3(100, 0, 0),    Vec3(0, 100, 0),
                           Vec3(0, 0, 9000), Vec3(100, 0, 9000), Vec3(0, 100, 9000)};
    const uint32 near[] = {0, 1, 2};
    const uint32 away[] = {3, 4, 5};
    const PolygonSpec polygons[] = {{Span<const uint32>(near, 3), 0},
                                    {Span<const uint32>(far ? away : near, 3), 1}};
    const StringView names[] = {"Red", "Blue"};
    out.discardedAttributes = text == "plain lossy";
    if (!BuildPolygonMesh(out.source, Span<const Vec3>(points, far ? 6 : 3), polygons, 2, false) ||
        !SlotNames(out.source, names)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!out.skinned || text == "weightless" || text == "boneless") {
        return Result<void>::Success();
    }

    auto weights = out.source.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                           MeshValueType::BoneInfluences, 1);
    if (!weights) {
        return Result<void>::Failure(weights.Error());
    }

    const BoneInfluence influence{static_cast<uint16>(grown ? 1 : 0), BoneWeightTotal};
    for (uint32 vertex = 0; vertex < 3; ++vertex) {
        auto set = out.source.SetInfluences(weights.Value(), vertex,
                                            Span<const BoneInfluence>(&influence, 1));
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// 기본 원본의 파일만 아는 재임포트다.
class MainSource final : public editor::AssetWindowReimport {
public:
    explicit MainSource(Allocator& allocator) noexcept : path(allocator) {
    }

    bool CanReimport() const noexcept override {
        return true;
    }

    bool IsBusy() const noexcept override {
        return false;
    }

    Result<void> Request(AssetReimportMode, DoneCallback&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SourceFile(String& out, bool& found) const noexcept override {
        found = exists;
        return out.TryAssign(path.View());
    }

    String path;
    bool exists = false;
};

// 시험 장면 Body의 내용 임포트다: 읽기 등록부, 파일 물음의 대역, 창의 대역, 기본 원본.
struct Flow {
    explicit Flow(Scene& scene, Allocator* importAllocator = nullptr,
                  editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : scene(scene), readers(scene.allocator), app(scene.allocator), script(scene.allocator),
          window(scene.allocator, "Reimport Content"), main(scene.allocator), files(scene) {
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto service = SharedPtr<QueuedSystemModal>::TryMake(scene.allocator, scene.allocator);
        auto made = SharedPtr<SkeletalContentImport>::TryMake(
            scene.allocator, importAllocator != nullptr ? *importAllocator : scene.allocator);
        ready = root && service && made &&
                readers.Add({.name = "Rock",
                             .extensions = RockExtensions,
                             .read = &ReadRock,
                             .inspect = &InspectRock});
        if (!ready) {
            return;
        }

        modal = service.Value();
        import = made.Value();
        app.SetRoot(root.Value());
        app.BeginFrame();
        ready = app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)).IsOk() &&
                import
                    ->Start({.document = scene.bodyDoc,
                             .commands = &scene.commands,
                             .mesh = scene.body,
                             .assets = &scene.assets.session,
                             .readers = &readers,
                             .window = &window,
                             .reimport = &main,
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

    // 기본 원본을 name으로 두고 글 text를 쓴다.
    bool PutMain(StringView name, StringView text) noexcept {
        main.exists = files.Put(name, text);
        return main.exists && main.path.TryAssign(files.PathOf(name).View()).IsOk();
    }

    // name에 text를 써 두고 content를 그 파일로 읽는다(물음에서 고른다).
    ErrorCode Read(SkeletalMeshContent content, StringView name, StringView text) noexcept {
        if (!files.Put(name, text) || !files.Pick(script, name)) {
            return ErrorCode::IoError;
        }

        return Import(content, AssetReimportMode::NewFile);
    }

    ErrorCode Import(SkeletalMeshContent content,
                     AssetReimportMode mode = AssetReimportMode::Recorded) noexcept {
        auto started = import->Import(
            content, mode,
            SkeletalContentImport::DoneCallback::CreateLambda([this](bool imported) noexcept {
                ++done;
                succeeded = imported;
            }));
        modal->RunAll();
        return started ? ErrorCode::None : started.Error();
    }

    // 정점 0이 붙은 본이다(가중치가 없으면 MeshNoIndex).
    uint32 BoneOfLod0() noexcept {
        MeshSource source(scene.allocator);
        editor::MeshEditTarget target;
        target.Set(MeshEditorKind::Skeletal, *scene.bodyDoc, scene.commands, scene.body);
        const MeshSourceData* from = nullptr;
        CHECK(target.Visit(false, editor::MeshVisitor::CreateLambda(
                                      [&from](const editor::MeshView& view) noexcept {
                                          from = &view.skeletalMesh->sourceLods[0].source;
                                          return Result<bool>::Success(false);
                                      })));
        if (from == nullptr || !target.LoadSource(*from, source)) {
            return MeshNoIndex;
        }

        const uint32 key =
            source.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
        return key != MeshNoAttribute && source.Influences(key, 0).Size() == 1
                   ? source.Influences(key, 0)[0].boneIndex
                   : MeshNoIndex;
    }

    usize Bones() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&count](const SkeletalMesh& mesh) noexcept {
            count = mesh.bones.bones.Size();
            return true;
        }));
        return count;
    }

    // content에 기록된 파일이 name인지다(빈 이름은 기록 없음).
    bool Records(SkeletalMeshContent content, StringView name) noexcept {
        return scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            const MeshLodImportFile& file = content == SkeletalMeshContent::Geometry
                                                ? mesh.contentSources.geometry
                                                : mesh.contentSources.skinWeights;
            return name.IsEmpty() ? file.path.IsEmpty()
                                  : !file.root.IsEmpty() && EndsWith(file.path.View(), name);
        });
    }

    SkeletalMeshContent Last() noexcept {
        auto sources = import->ReadSources();
        CHECK(sources);
        return sources ? sources.Value().last : SkeletalMeshContent::All;
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    Scene& scene;
    MeshFileReaderRegistry readers;
    ui::Application app;
    SharedPtr<QueuedSystemModal> modal;
    ScriptedFileDialog script;
    RecordingWindow window;
    MainSource main;
    SourceArt files;
    SharedPtr<SkeletalContentImport> import;
    uint32 done = 0;
    bool succeeded = false;
    bool ready = false;
};

// 장면의 Body를 기록 없이 고친다.
template <class Fn>
bool ChangeBody(Scene& scene, Fn&& fn) noexcept {
    auto borrowed = scene.Registry().ResolveForWrite<SkeletalMesh>(scene.Access(), scene.body);
    if (!borrowed) {
        return false;
    }

    auto value = borrowed.Value().Get();
    return value && fn(*value.Value());
}

// 본 "root" 하나인 스켈레톤을 만들어 Body에 잇는다(실패하면 null).
ObjectHandle AddSkeleton(Scene& scene) noexcept {
    if (!scene.Create("/Game/Bones", ObjectTypeIdOf<Skeleton>(), SkeletonId)) {
        return {};
    }

    const ObjectHandle skeleton = RepresentativeOf(scene.assets.session.Packages(), SkeletonId);
    {
        auto borrowed = scene.Registry().ResolveForWrite<Skeleton>(scene.Access(), skeleton);
        if (!borrowed) {
            return {};
        }

        auto value = borrowed.Value().Get();
        BoneInfo root(scene.Registry().ObjectAllocator());
        root.name = scene.Intern("root");
        if (!value || !root.exportName.TryAssign("root") ||
            !value.Value()->bones.bones.TryPushBack(Move(root)) ||
            !value.Value()->bones.referencePose.TryPushBack(Transform()) ||
            !value.Value()->retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
            return {};
        }
    }

    const bool linked = ChangeBody(scene, [&](SkeletalMesh& mesh) noexcept {
        return scene.Registry()
            .SetReference(scene.Access(), scene.body, mesh.skeleton, skeleton)
            .IsOk();
    });
    return linked ? skeleton : ObjectHandle{};
}

// 정점 0을 옮기는 morph name을 LOD 0의 원본에 쓰고 파일로 넣은 것으로 적는다. 기록하지 않는다.
bool AddFileMorph(Scene& scene, StringView name) noexcept {
    editor::MeshEditTarget target;
    target.Set(MeshEditorKind::Skeletal, *scene.bodyDoc, scene.commands, scene.body);
    MeshSource source(scene.allocator);
    if (!target.Visit(false, editor::MeshVisitor::CreateLambda(
                                 [&](const editor::MeshView& view) noexcept -> Result<bool> {
                                     auto read = target.LoadSource(
                                         view.skeletalMesh->sourceLods[0].source, source);
                                     return read ? Result<bool>::Success(false)
                                                 : Result<bool>::Failure(read.Error());
                                 }))) {
        return false;
    }

    MeshSource shape(scene.allocator);
    if (!shape.CopyFrom(source)) {
        return false;
    }

    shape.Positions()[0].z += 5.0f;
    MeshSourceData staged(scene.Registry().ObjectAllocator());
    MeshLodImportFile file(scene.Registry().ObjectAllocator());
    return WriteMorphShape(shape, name, MorphShapeNormals::Ignore, source) &&
           StageMeshSource(scene.assets.session.Packages(),
                           scene.bodyDoc->AsAssetDocument()->GetAssetId(), source,
                           *scene.Registry().Names(), staged) &&
           file.path.TryAssign("Art/Smile.trock") &&
           ChangeBody(scene, [&](SkeletalMesh& mesh) noexcept {
               return ImportMorphTarget(mesh, 0, scene.Intern(name), Move(staged), Move(file))
                   .IsOk();
           });
}

// 스켈레톤의 본 수다(본마다 리타기팅 방식이 없으면 0).
usize SkeletonBones(Scene& scene, ObjectHandle skeleton) noexcept {
    usize count = 0;
    CHECK(scene.ReadMesh<Skeleton>(skeleton, [&count](const Skeleton& value) noexcept {
        count = value.bones.bones.Size();
        return value.retargetModes.Size() == count;
    }));
    return count;
}

} // namespace

// 가중치만 읽으면 형상은 그대로이고 본과 가중치가 파일의 것이 된다. 이어 형상만 읽으면 그 가중치를
// 지킨다. 내용마다 실행 취소 기록 하나와 파일 기록 하나다.
TEST(SkeletalContentImportFlow_SkinThenGeometry) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    const usize undos = flow.History().UndoCount();
    CHECK(flow.import->CanImport() && flow.Last() == SkeletalMeshContent::All);
    REQUIRE(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None);
    CHECK(flow.script.shown == 1 && !flow.script.multiple &&
          flow.script.title.View() == "Choose a file to import skinning weights");
    CHECK(flow.done == 1u && flow.succeeded && flow.window.errors == 0u &&
          flow.window.notices == 1u &&
          flow.window.notice.View() == "Skinning weights imported successfully!");
    CHECK(flow.Bones() == 2u && flow.BoneOfLod0() == 1u &&
          flow.Last() == SkeletalMeshContent::SkinWeights);
    CHECK(flow.Records(SkeletalMeshContent::SkinWeights, SkinName) &&
          flow.Records(SkeletalMeshContent::Geometry, {}));
    CHECK(flow.History().UndoCount() == undos + 1 &&
          flow.History().NextUndoTitle() == StringView("Reimport Skinning Weights"));

    REQUIRE(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain far") == ErrorCode::None);
    CHECK(flow.script.title.View() == "Choose a file to import geometry");
    CHECK(flow.window.errors == 0u && flow.window.notices == 2u &&
          flow.window.notice.View() == "Geometry imported successfully!" &&
          flow.window.detail.View() == "1 warning. See the log." && flow.window.logLink);
    CHECK(flow.BoneOfLod0() == 1u && flow.Bones() == 2u &&
          flow.Last() == SkeletalMeshContent::Geometry);
    CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].source.vertexCount == 6 && mesh.materialSlots.Size() == 4 &&
               mesh.materialSlots[3].importedSlotName == scene.Intern("Blue");
    }));
    CHECK(flow.Records(SkeletalMeshContent::Geometry, ShapeName) &&
          flow.Records(SkeletalMeshContent::SkinWeights, SkinName));
    CHECK(flow.History().UndoCount() == undos + 2 &&
          flow.History().NextUndoTitle() == StringView("Reimport Geometry"));

    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(flow.Last() == SkeletalMeshContent::SkinWeights && flow.BoneOfLod0() == 1u &&
          flow.Records(SkeletalMeshContent::Geometry, {}));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(flow.Bones() == 1u && flow.BoneOfLod0() == MeshNoIndex &&
          flow.Last() == SkeletalMeshContent::All);
    REQUIRE(scene.commands.Redo(scene.Header(scene.bodyDoc)).IsSuccess() &&
            scene.commands.Redo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(flow.Last() == SkeletalMeshContent::Geometry && flow.BoneOfLod0() == 1u);
}

// 파일로 넣은 morph는 토폴로지가 같은 형상을 다시 읽으면 남고, 다르면 빠지고 Warning을 남긴다.
TEST(SkeletalContentImportFlow_GeometryCarriesMorphs) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready &&
            flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None &&
            flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
    REQUIRE(AddFileMorph(scene, "Smile"));
    const auto carries = [&]() noexcept {
        const Name attribute = scene.Intern("Morph-Smile");
        const Name morph = scene.Intern("Smile");
        return scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            const SkeletalMeshSourceLod& lod = mesh.sourceLods[0];
            bool written = false;
            for (const MeshAttributeRecord& record : lod.source.attributes) {
                written = written || record.name == attribute;
            }

            return written && FindMorphFile(lod, morph) != nullptr;
        });
    };
    REQUIRE(carries());
    REQUIRE(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
    CHECK(flow.window.errors == 0u && flow.window.detail.View() == "" && carries());

    REQUIRE(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain far") == ErrorCode::None);
    CHECK(flow.window.errors == 0u && flow.window.detail.View() == "2 warnings. See the log." &&
          !carries() && scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
              return mesh.sourceLods[0].morphFiles.IsEmpty();
          }));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(carries());
}

// 다시 읽을 파일: 기록이 있으면 묻지 않고 그 파일, 없으면 기본 원본의 파일이고(기록하지 않는다),
// 없어진 파일은 그 폴더에서 묻는다.
TEST(SkeletalContentImportFlow_ChoosesFile) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    String file(scene.allocator);
    REQUIRE(flow.import->SourceFile(SkeletalMeshContent::SkinWeights, file));
    CHECK(file.IsEmpty());
    REQUIRE(flow.PutMain(MainName, "skin"));
    for (const SkeletalMeshContent content :
         {SkeletalMeshContent::All, SkeletalMeshContent::Geometry,
          SkeletalMeshContent::SkinWeights}) {
        REQUIRE(flow.import->SourceFile(content, file));
        CHECK(file.View() == flow.main.path.View());
    }

    // 기본 원본의 파일을 쓰면 따로 기록하지 않는다.
    CHECK(flow.Import(SkeletalMeshContent::SkinWeights) == ErrorCode::None);
    CHECK(flow.script.shown == 0 && flow.window.notices == 1u && flow.BoneOfLod0() == 0u &&
          flow.Records(SkeletalMeshContent::SkinWeights, {}) &&
          flow.Last() == SkeletalMeshContent::SkinWeights);
    auto sources = flow.import->ReadSources();
    CHECK(sources && !sources.Value().separate);

    REQUIRE(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
    sources = flow.import->ReadSources();
    CHECK(flow.script.shown == 1 && EndsWith(flow.script.directory.View(), "SourceArt") &&
          sources && sources.Value().separate);
    REQUIRE(flow.import->SourceFile(SkeletalMeshContent::Geometry, file));
    CHECK(file.View() == flow.files.PathOf(ShapeName).View());
    CHECK(flow.Import(SkeletalMeshContent::Geometry) == ErrorCode::None);
    CHECK(flow.script.shown == 1 && flow.window.notices == 3u);

    REQUIRE(flow.files.Remove(ShapeName) && flow.files.Put("Other.trock", "plain") &&
            flow.files.Pick(flow.script, "Other.trock"));
    CHECK(flow.Import(SkeletalMeshContent::Geometry) == ErrorCode::None);
    CHECK(flow.script.shown == 2 && EndsWith(flow.script.directory.View(), "SourceArt") &&
          flow.Records(SkeletalMeshContent::Geometry, "Other.trock"));

    // 묻지 않고 주는 파일도 기록한다.
    REQUIRE(flow.files.Put(SkinName, "skin"));
    CHECK(flow.import->ImportFile(SkeletalMeshContent::SkinWeights,
                                  flow.files.PathOf(SkinName).View()));
    CHECK(flow.script.shown == 2 && flow.Records(SkeletalMeshContent::SkinWeights, SkinName));
    CHECK(flow.window.errors == 0u);
}

// 스킨이 있는 파일도 형상으로 읽는다(그 가중치는 버린다). 빠뜨린 속성은 경고로 센다.
TEST(SkeletalContentImportFlow_GeometryFromSkinnedFile) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    REQUIRE(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "skin") == ErrorCode::None);
    CHECK(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "grown") == ErrorCode::None);
    CHECK(flow.window.errors == 0u && flow.Bones() == 1u && flow.BoneOfLod0() == 0u &&
          flow.window.detail.View().IsEmpty());
    CHECK(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain lossy") == ErrorCode::None);
    CHECK(flow.window.errors == 0u && flow.window.logLink &&
          flow.window.detail.View() == "1 warning. See the log.");
}

// 쓸 수 없는 파일은 까닭을 창으로 알리고 메시·실행 취소 기록·bulk를 두지 않는다. 취소는 조용하다.
TEST(SkeletalContentImportFlow_BadFiles) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    // 옮길 가중치가 아직 없다.
    CHECK(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
    CHECK(flow.window.errors == 1u && !flow.succeeded && flow.done == 1u &&
          flow.window.message.View() ==
              "Failed to import the geometry: LOD0 of the mesh has no skin weights to keep.");
    REQUIRE(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "skin") == ErrorCode::None);
    REQUIRE(ChangeBody(scene, [&scene](SkeletalMesh& mesh) noexcept {
        BoneSocket socket;
        socket.name = scene.Intern("Grip");
        socket.boneName = scene.Intern("root");
        return mesh.sockets.TryPushBack(Move(socket)).IsOk();
    }));

    const usize undos = flow.History().UndoCount();
    const usize bulks = BulkCountOf(scene, BodyId);
    const uint32 notices = flow.window.notices;
    struct Row {
        SkeletalMeshContent content;
        StringView text;
        // 비면 글을 보지 않는다(오류 코드 글).
        StringView message;
    };

    constexpr StringView NoTriangles =
        "Failed to import the skinning weights: the file has no triangles.";
    const Row rows[] = {
        {SkeletalMeshContent::Geometry, "broken", {}},
        {SkeletalMeshContent::Geometry, "unknown", {}},
        {SkeletalMeshContent::Geometry, "empty",
         "Failed to import the geometry: the file has no triangles."},
        {SkeletalMeshContent::SkinWeights, "broken", {}},
        {SkeletalMeshContent::SkinWeights, "plain", {}},
        {SkeletalMeshContent::SkinWeights, "empty", NoTriangles},
        {SkeletalMeshContent::SkinWeights, "boneless",
         "Failed to import the skinning weights: the file has no bones."},
        {SkeletalMeshContent::SkinWeights, "weightless",
         "Failed to import the skinning weights: the file has no skin weights."},
        {SkeletalMeshContent::SkinWeights, "crowded",
         "Failed to import the skinning weights: the bones of the file are not valid ('extra')."},
        {SkeletalMeshContent::SkinWeights, "other",
         "Failed to import the skinning weights: the file has no bone 'root', which the socket "
         "'Grip' uses."},
    };
    uint32 errors = flow.window.errors;
    const auto untouched = [&]() noexcept {
        return flow.History().UndoCount() == undos && BulkCountOf(scene, BodyId) == bulks &&
               flow.window.notices == notices && flow.Bones() == 1u && flow.BoneOfLod0() == 0u &&
               flow.Last() == SkeletalMeshContent::SkinWeights && flow.import->CanImport();
    };
    for (const Row& row : rows) {
        flow.succeeded = true;
        CHECK(flow.Read(row.content, "Bad.trock", row.text) == ErrorCode::None);
        CHECK(flow.window.errors == ++errors && !flow.succeeded && untouched());
        CHECK(row.message.IsEmpty() || flow.window.message.View() == row.message);
    }

    const uint32 done = flow.done;
    REQUIRE(flow.files.Pick(flow.script, {}));
    CHECK(flow.Import(SkeletalMeshContent::Geometry, AssetReimportMode::NewFile) ==
          ErrorCode::None);
    CHECK(flow.done == done + 1 && !flow.succeeded && flow.window.errors == errors && untouched());

    // 대화상자를 열지 못했거나 읽는 형식이 아니다.
    flow.modal->fail = ErrorCode::OutOfMemory;
    CHECK(flow.Import(SkeletalMeshContent::Geometry, AssetReimportMode::NewFile) ==
          ErrorCode::None);
    CHECK(flow.window.errors == ++errors && flow.done == done + 2 && untouched());
    flow.modal->fail = ErrorCode::None;
    CHECK(flow.Read(SkeletalMeshContent::Geometry, "Shape.other", "plain") == ErrorCode::None);
    CHECK(flow.window.errors == ++errors && untouched());
}

// LOD 0의 옛 원본을 읽지 못하면 형상 임포트는 그 오류로 실패한다. 자기 원본을 줄이는 LOD는 섹션이
// 구운 원본에서 오므로, 구운 원본만 읽지 못해도 섹션 설정을 잃지 않게 실패한다.
TEST(SkeletalContentImportFlow_UnreadablePreviousSource) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    REQUIRE(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "skin") == ErrorCode::None);
    const usize undos = flow.History().UndoCount();
    const usize bulks = BulkCountOf(scene, BodyId);
    const BulkDataRef missing{.bulkId = 0x7FFFFFF0, .rawBytes = 16};
    const auto fails = [&](uint32 errors) noexcept {
        CHECK(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
        return flow.window.errors == errors && !flow.succeeded &&
               flow.window.message.View() !=
                   "Failed to import the geometry: LOD0 of the mesh has no skin weights to keep." &&
               flow.History().UndoCount() == undos && BulkCountOf(scene, BodyId) == bulks;
    };
    REQUIRE(ChangeBody(scene, [&missing](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[0];
        lod.reduction.baseLod = 0;
        lod.reduction.percentTriangles = 0.5f;
        lod.hasBakedSource = true;
        lod.bakedSource.topology = missing;
        return IsSkeletalMeshLodGenerated(lod, 0);
    }));
    CHECK(fails(1));
    REQUIRE(ChangeBody(scene, [&missing](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[0].hasBakedSource = false;
        mesh.sourceLods[0].source.topology = missing;
        return true;
    }));
    CHECK(fails(2));
}

// 쓰기가 실패하면(슬롯이 상한) 되돌리고 넣어 둔 bulk를 뗀다.
TEST(SkeletalContentImportFlow_FailedWriteIsReverted) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready);
    REQUIRE(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "skin") == ErrorCode::None);
    REQUIRE(ChangeBody(scene, [&scene](SkeletalMesh& mesh) noexcept {
        while (mesh.materialSlots.Size() < SkeletalMeshMaxMaterialSlots) {
            if (!scene.Registry().AddElement(scene.Access(), scene.body, mesh.materialSlots)) {
                return false;
            }
        }

        return true;
    }));
    const usize undos = flow.History().UndoCount();
    const usize bulks = BulkCountOf(scene, BodyId);
    CHECK(flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None);
    CHECK(flow.window.errors == 1u && !flow.succeeded && flow.History().UndoCount() == undos &&
          BulkCountOf(scene, BodyId) == bulks && flow.import->CanImport() &&
          flow.Last() == SkeletalMeshContent::SkinWeights);
}

// 스켈레톤에 없는 본이 있으면 스켈레톤도 고친다. 실행 취소 하나가 둘을 되돌린다. 스켈레톤을 쓸 수
// 없으면 메시도 그대로다.
TEST(SkeletalContentImportFlow_GrowsSkeleton) {
    Scene scene;
    REQUIRE(scene.ready);
    EditorPackageSet& packages = scene.assets.session.Packages();
    const ObjectHandle skeleton = AddSkeleton(scene);
    REQUIRE(!skeleton.IsNull());
    const auto bones = [&]() noexcept { return SkeletonBones(scene, skeleton); };
    Flow flow(scene);
    REQUIRE(flow.ready && bones() == 1u);
    REQUIRE(packages.SetDirty(FixedId(SkeletonId), false));
    CHECK(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "other") == ErrorCode::None);
    CHECK(flow.window.message.View() ==
          "Failed to import the skinning weights: the bone 'spine' of the file does not match the "
          "skeleton of the mesh.");
    CHECK(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "skin") == ErrorCode::None);
    CHECK(flow.window.errors == 1u && !packages.Find(FixedId(SkeletonId))->dirty);

    const usize undos = flow.History().UndoCount();
    CHECK(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None);
    CHECK(flow.window.errors == 1u && bones() == 2u && flow.Bones() == 2u &&
          packages.Find(FixedId(SkeletonId))->dirty && flow.History().UndoCount() == undos + 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(bones() == 1u && flow.Bones() == 1u && !packages.Find(FixedId(SkeletonId))->dirty);

    const usize bulks = BulkCountOf(scene, BodyId);
    REQUIRE(packages.MarkReadOnly(FixedId(SkeletonId)));
    CHECK(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None);
    CHECK(flow.window.errors == 2u && bones() == 1u && flow.Bones() == 1u &&
          BulkCountOf(scene, BodyId) == bulks);
}

// 시작하지 못하는 때: 전체 내용, 묻는 중, 다른 편집이 열림, 읽기 전용, 놓은 뒤. 묻는 동안 놓으면
// 결과를 버리고 끝 알림도 부르지 않는다.
TEST(SkeletalContentImportFlow_Refusals) {
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene);
    REQUIRE(flow.ready && flow.files.Put(SkinName, "skin") &&
            flow.files.Pick(flow.script, SkinName));
    CHECK(flow.Import(SkeletalMeshContent::All) == ErrorCode::InvalidArgument && flow.done == 0u);

    REQUIRE(flow.import->Import(SkeletalMeshContent::SkinWeights, AssetReimportMode::NewFile));
    CHECK(flow.import->IsBusy() && !flow.import->CanImport());
    auto second = flow.import->Import(SkeletalMeshContent::Geometry, AssetReimportMode::NewFile);
    CHECK(!second && second.Error() == ErrorCode::Busy);
    // 고르는 동안 읽기 전용이 되었다.
    scene.bodyDoc->SetReadOnly(true);
    flow.modal->RunAll();
    CHECK(flow.window.errors == 1u && flow.Last() == SkeletalMeshContent::All);
    CHECK(flow.Import(SkeletalMeshContent::SkinWeights) == ErrorCode::InvalidArgument);
    scene.bodyDoc->SetReadOnly(false);

    auto begun = flow.History().Begin("Outside");
    REQUIRE(begun);
    CHECK(flow.Import(SkeletalMeshContent::SkinWeights, AssetReimportMode::NewFile) ==
          ErrorCode::None);
    CHECK(flow.window.errors == 2u && flow.Last() == SkeletalMeshContent::All);
    REQUIRE(flow.History().Cancel(begun.Value()));

    const uint32 done = flow.done;
    REQUIRE(flow.import->Import(SkeletalMeshContent::SkinWeights, AssetReimportMode::NewFile,
                                SkeletalContentImport::DoneCallback::CreateLambda(
                                    [&flow](bool) noexcept { ++flow.done; })));
    flow.import->Release();
    flow.modal->RunAll();
    CHECK(flow.done == done && flow.window.errors == 2u && flow.window.notices == 0u);
    CHECK(flow.Import(SkeletalMeshContent::SkinWeights) == ErrorCode::NotReady);
    auto sources = flow.import->ReadSources();
    CHECK(!sources && sources.Error() == ErrorCode::NotReady);
}

// 흐름의 할당이 몇 번째에서 실패해도 메시·실행 취소 기록·bulk가 그대로이거나 임포트가 끝까지 된다.
TEST(SkeletalContentImportFlow_AllocationFailures) {
    Scene scene;
    REQUIRE(scene.ready);
    editor_session_test::TaggedFailAllocator failing(scene.allocator);
    Flow flow(scene, &failing);
    REQUIRE(flow.ready &&
            flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None &&
            flow.Read(SkeletalMeshContent::Geometry, ShapeName, "plain") == ErrorCode::None &&
            flow.window.errors == 0u);
    for (const SkeletalMeshContent content :
         {SkeletalMeshContent::SkinWeights, SkeletalMeshContent::Geometry}) {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            const usize undos = flow.History().UndoCount();
            const usize bulks = BulkCountOf(scene, BodyId);
            const uint32 notices = flow.window.notices;
            failing.FailOnAttempt(attempt);
            (void)flow.Import(content);
            const bool failed = failing.Failed();
            failing.DisableFailure();
            REQUIRE(flow.Bones() == 2u && flow.BoneOfLod0() == 1u && flow.import->CanImport());
            if (flow.window.notices == notices) {
                ++failures;
                REQUIRE(failed && flow.History().UndoCount() == undos &&
                        BulkCountOf(scene, BodyId) == bulks);
            } else if (!failed) {
                break;
            }
        }

        CHECK(failures > 0u);
    }
}

// 세션과 Registry의 할당이 몇 번째에서 실패해도(원본 bulk 두기, 스켈레톤을 고친 뒤의 메시 쓰기,
// 기록) 메시·스켈레톤·실행 취소 기록·bulk가 그대로이거나 임포트가 끝까지 된다.
TEST(SkeletalContentImportFlow_SessionAllocationFailures) {
    SystemAllocator system;
    editor_session_test::TaggedFailAllocator failing(system);
    Scene scene(&failing);
    REQUIRE(scene.ready);
    const ObjectHandle skeleton = AddSkeleton(scene);
    REQUIRE(!skeleton.IsNull());
    Flow flow(scene);
    REQUIRE(flow.ready && flow.PutMain(MainName, "grown"));
    const auto undo = [&]() noexcept {
        return scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
    };
    const auto run = [&](SkeletalMeshContent content, usize bones, uint32 bone) noexcept {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            const usize undos = flow.History().UndoCount();
            const usize bulks = BulkCountOf(scene, BodyId);
            const uint32 notices = flow.window.notices;
            failing.FailOnAttempt(attempt);
            (void)flow.Import(content);
            const bool failed = failing.Failed();
            failing.DisableFailure();
            const bool imported = flow.window.notices != notices;
            REQUIRE(flow.import->CanImport() && !flow.History().IsOpen());
            if (imported) {
                REQUIRE(flow.Last() == content && flow.Bones() == 2u &&
                        SkeletonBones(scene, skeleton) == 2u && undo());
            } else {
                ++failures;
                REQUIRE(failed && flow.History().UndoCount() == undos &&
                        BulkCountOf(scene, BodyId) == bulks);
            }

            REQUIRE(flow.Bones() == bones && SkeletonBones(scene, skeleton) == bones &&
                    flow.BoneOfLod0() == bone);
            if (imported && !failed) {
                break;
            }
        }

        CHECK(failures > 0u);
    };
    run(SkeletalMeshContent::SkinWeights, 1, MeshNoIndex);
    REQUIRE(flow.Import(SkeletalMeshContent::SkinWeights) == ErrorCode::None && flow.succeeded);
    run(SkeletalMeshContent::Geometry, 2, 1);
}

// 메시 도구의 변경을 먼저 적용하지 못하면 임포트하지 않고 까닭을 알린다.
TEST(SkeletalContentImportFlow_MeshEditsComeFirst) {
    SystemAllocator allocator;
    mesh_editor_extension_test::MeshEditGate gate(allocator);
    Scene scene;
    REQUIRE(scene.ready);
    Flow flow(scene, nullptr, &gate.extensions);
    REQUIRE(flow.ready);
    const uint64 revision = scene.bodyDoc->Revision();
    (void)flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown");
    CHECK(gate.calls == 1u && flow.done == 1u && !flow.succeeded && flow.window.errors == 1u &&
          scene.bodyDoc->Revision() == revision);
    gate.error = ErrorCode::None;
    CHECK(flow.Read(SkeletalMeshContent::SkinWeights, SkinName, "grown") == ErrorCode::None);
    CHECK(gate.calls == 2u && flow.done == 2u && flow.succeeded);
}

} // namespace skeletal_content_import_flow_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
