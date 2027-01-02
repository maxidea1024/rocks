#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/HlodInstancesBuilder.h>
#include <HlodBuild/HlodStandInBaker.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <TargetProfiles/TargetProfile.h>
#include <TargetProfiles/TargetProfiles.module.generated.h>

// 대신 하나를 준비하고 굽는 시험이다(Docs/Design/Hlod 3.5·4.1절).
namespace rocks::mesh_batch_test::hlod_stand_in_baker_file {

namespace {

constexpr uint64 LayerAsset = 5971;
constexpr uint64 MissingMesh = 5972;
constexpr uint64 MissingLayer = 5973;
constexpr double VisibleDistance = 25600.0;
constexpr Vec3d MeshMin{-10.0, -20.0, 0.0};
constexpr Vec3d MeshMax{10.0, 20.0, 40.0};

Result<bool> ReadMeshBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                         Box<double>& box) noexcept {
    box = Box<double>(MeshMin, MeshMax);
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook MeshBoundsHook{&ReadMeshBox};

struct BakerScene : MeshBatchScene {
    explicit BakerScene(const char* name) noexcept
        : MeshBatchScene(name), profile(scene.env.allocator), builders(scene.env.allocator) {
        AssetTypeHooks hooks;
        hooks.extension = &MeshBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
        if (registered) {
            bounds = Move(registered.Value());
        }

        ready = ready && bounds.IsActive() && RegisterHlodTypes(scene.env.modules).IsOk() &&
                generated::TargetProfiles::RegisterModuleTypes(scene.env.modules).IsOk() &&
                builders.Add(instances).IsOk() &&
                Create("/Game/Hlod/Near", GeneratedType<HlodLayerAsset>::Id(), LayerAsset) &&
                Create("/Game/Meshes/Chair", GeneratedType<StaticMesh>::Id(), ChairMesh) &&
                scene.set->Save(FixedId(ChairMesh), scene.lock, EditorSaveOptions{}).IsOk();
    }

    Allocator& GetAllocator() noexcept {
        return scene.env.allocator;
    }

    bool Create(StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(GetAllocator(), path);
        return logical && scene.set->Create(logical.Value(), type, FixedId(id)).IsOk();
    }

    // 열린 에셋의 대표 객체를 고친다.
    template <class T, class Fn>
    bool EditAsset(uint64 id, Fn&& fn) noexcept {
        const EditorPackageInfo* info = scene.set->Find(FixedId(id));
        if (info == nullptr) {
            return false;
        }

        ObjectRegistry& registry = scene.set->Registry();
        auto object = registry.FindChild(scene.set->Access(), info->package, "");
        if (!object) {
            return false;
        }

        auto borrowed = registry.ResolveForWrite<T>(scene.set->Access(), object.Value());
        auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
        return value && fn(*value.Value());
    }

    bool AddSource(Array<HlodSource>& out, uint64 actor, uint64 mesh, double x) noexcept {
        HlodSource source(GetAllocator());
        source.actor = Guid{97, actor};
        source.mesh = FixedId(mesh);
        source.canInstance = true;
        source.bounds = Box<double>(MeshMin + Vec3d(x, 0.0, 0.0), MeshMax + Vec3d(x, 0.0, 0.0));
        Mat4d world = Mat4d::Identity();
        world.m[12] = x;
        return source.component.TryAssign("Mesh") && source.instances.TryPushBack(world) &&
               out.TryPushBack(Move(source));
    }

    // 의자 둘을 준비한다.
    Result<bool> Prepare(HlodStandInBaker& baker, HlodPreparedStandIn& out,
                         HlodStandInFailure& failure, uint64 layer = LayerAsset,
                         uint64 second = ChairMesh,
                         Span<const ContentHash> contents = {}) noexcept {
        Array<HlodSource> sources(GetAllocator());
        if (!AddSource(sources, 1, ChairMesh, 0.0) || !AddSource(sources, 2, second, 100.0)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        const Box<double> box(MeshMin, MeshMax + Vec3d(100.0, 0.0, 0.0));
        return baker.Prepare(FixedId(layer), sources, contents, VisibleDistance, box, out, failure);
    }

    // 새 굽기에서 얻는 key다.
    ContentHash Key() noexcept {
        HlodStandInBaker baker = MakeBaker();
        HlodPreparedStandIn prepared(GetAllocator());
        HlodStandInFailure failure(GetAllocator());
        CHECK(baker.Begin());
        auto ready = Prepare(baker, prepared, failure);
        CHECK((ready && ready.Value()));
        return prepared.key;
    }

    HlodStandInBaker MakeBaker() noexcept {
        return HlodStandInBaker(GetAllocator(), *scene.set, scene.project.files,
                                scene.project.index, builders, profile);
    }

    AssetTypeHookRegistration bounds;
    TargetProfile profile;
    HlodInstancesBuilder instances;
    HlodBuilderTable builders;
};

} // namespace

TEST(HlodStandInBaker_BakesInstances) {
    BakerScene scene("hlod-baker");
    REQUIRE(scene.ready);
    HlodStandInBaker baker = scene.MakeBaker();
    REQUIRE(baker.Begin());
    HlodPreparedStandIn prepared(scene.GetAllocator());
    HlodStandInFailure failure(scene.GetAllocator());
    auto ready = scene.Prepare(baker, prepared, failure);
    REQUIRE((ready && ready.Value()));
    REQUIRE(prepared.parts.Size() == 1);
    // 메시가 같은 소스는 값을 한 번만 적는다.
    CHECK((prepared.parts[0].meshes.Size() == 1 && prepared.parts[0].sources.Size() == 2));
    Array<HlodOutputComponent> components(scene.GetAllocator());
    auto baked = baker.Bake(prepared, components, failure);
    REQUIRE((baked && baked.Value()));
    REQUIRE(components.Size() == 1);
    CHECK((components[0].instances.Size() == 2 && components[0].mesh == FixedId(ChairMesh)));
}

TEST(HlodStandInBaker_KeyFollowsTheLayerAndTheProfile) {
    BakerScene scene("hlod-baker-key");
    REQUIRE(scene.ready);
    const ContentHash first = scene.Key();
    CHECK(first == scene.Key());
    // 이 빌더가 읽지 않는 설정은 key를 바꾸지 않는다.
    REQUIRE(scene.EditAsset<HlodLayerAsset>(LayerAsset, [](HlodLayerAsset& layer) noexcept {
        layer.simplify = {};
        layer.customBuilder = {};
        return true;
    }));
    CHECK(first == scene.Key());
    REQUIRE(scene.EditAsset<HlodLayerAsset>(LayerAsset, [](HlodLayerAsset& layer) noexcept {
        layer.castShadow = false;
        return true;
    }));
    const ContentHash second = scene.Key();
    CHECK(!(second == first));
    scene.profile.polyte = true;
    CHECK(!(scene.Key() == second));
}

// 앞 단계 대신의 내용이 바뀌면 다시 굽는다.
TEST(HlodStandInBaker_KeyFollowsTheContentOfTheStageBelow) {
    BakerScene scene("hlod-baker-content");
    REQUIRE(scene.ready);
    HlodStandInBaker baker = scene.MakeBaker();
    REQUIRE(baker.Begin());
    HlodPreparedStandIn prepared(scene.GetAllocator());
    HlodStandInFailure failure(scene.GetAllocator());
    ContentHash content;
    const Span<const ContentHash> contents(&content, 1);
    auto ready = scene.Prepare(baker, prepared, failure, LayerAsset, ChairMesh, contents);
    REQUIRE((ready && ready.Value()));
    const ContentHash first = prepared.key;
    content.bytes[0] = 1;
    ready = scene.Prepare(baker, prepared, failure, LayerAsset, ChairMesh, contents);
    REQUIRE((ready && ready.Value()));
    CHECK(!(prepared.key == first));
}

// 준비한 뒤에 저장한 메시로 구운 결과는 쓰지 않는다.
TEST(HlodStandInBaker_RefusesMeshSavedWhileBaking) {
    BakerScene scene("hlod-baker-changed");
    REQUIRE(scene.ready);
    HlodStandInBaker baker = scene.MakeBaker();
    REQUIRE(baker.Begin());
    HlodPreparedStandIn prepared(scene.GetAllocator());
    HlodStandInFailure failure(scene.GetAllocator());
    auto ready = scene.Prepare(baker, prepared, failure);
    REQUIRE((ready && ready.Value()));
    REQUIRE(scene.EditAsset<StaticMesh>(ChairMesh, [](StaticMesh& mesh) noexcept {
        mesh.virtualGeometry.enabled = !mesh.virtualGeometry.enabled;
        return true;
    }));
    REQUIRE(scene.scene.set->Save(FixedId(ChairMesh), scene.scene.lock, EditorSaveOptions{}));
    Array<HlodOutputComponent> components(scene.GetAllocator());
    auto baked = baker.Bake(prepared, components, failure);
    REQUIRE(baked);
    CHECK((!baked.Value() && components.IsEmpty()));
    CHECK((failure.problem == HlodStandInProblem::SourceChanged &&
           failure.asset == FixedId(ChairMesh)));
}

// 한 대신의 실패는 오류가 아니고 까닭을 남긴다.
TEST(HlodStandInBaker_ReportsWhatIsMissing) {
    BakerScene scene("hlod-baker-missing");
    REQUIRE(scene.ready);
    HlodStandInBaker baker = scene.MakeBaker();
    REQUIRE(baker.Begin());
    HlodPreparedStandIn prepared(scene.GetAllocator());
    HlodStandInFailure failure(scene.GetAllocator());
    auto ready = scene.Prepare(baker, prepared, failure, MissingLayer);
    REQUIRE(ready);
    CHECK(!ready.Value());
    CHECK((failure.problem == HlodStandInProblem::LayerUnreadable &&
           failure.asset == FixedId(MissingLayer)));

    ready = scene.Prepare(baker, prepared, failure, LayerAsset, MissingMesh);
    REQUIRE(ready);
    CHECK(!ready.Value());
    CHECK((failure.problem == HlodStandInProblem::SourceMissing &&
           failure.asset == FixedId(MissingMesh)));

    REQUIRE(scene.EditAsset<HlodLayerAsset>(LayerAsset, [](HlodLayerAsset& layer) noexcept {
        layer.kind = HlodLayerKind::Merge;
        return true;
    }));
    ready = scene.Prepare(baker, prepared, failure);
    REQUIRE(ready);
    CHECK(!ready.Value());
    CHECK((failure.problem == HlodStandInProblem::BuilderMissing &&
           failure.builder.View() == "Merge"));
}

} // namespace rocks::mesh_batch_test::hlod_stand_in_baker_file
