#pragma once

#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"
#include "../../../Runtime/WorldIntegration/Tests/SplineMeshTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../LevelAssetsEditor/Tests/CookedLevelTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelComponentCookInput.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshComponentCook/SplineMeshCollisionCooker.h>
#include <MeshTools/StaticMeshCook.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

// 휘는 메시 충돌 쿠커 시험의 장면이다(Docs/Design/EngineRuntime 46.10절 시험 8): 정적 메시 에디터
// 패키지들이 있는 프로젝트, 휘는 메시를 두는 게임 World, 쿠커.
namespace rocks::test::spline_mesh_cook {

using namespace rocks::cooked_level_test;
using namespace rocks::test::spline_mesh_test_support;

// 메시는 x 0–100, y 0–100의 사각형이다(BuildQuad). 충돌 상자는 그 위아래 5 cm다.
inline constexpr double QuadSide = 100.0;
inline constexpr double QuadBoxHalfHeight = 5.0;
// 비탈의 길이와 높이다(cm).
inline constexpr double SlopeLength = 1000.0;
inline constexpr double SlopeHeight = 300.0;
inline constexpr uint64 SplineCookLevelId = 5601;

// 정적 메시 패키지 하나의 내용이다.
struct SplineCookMesh {
    uint64 id = 0;
    // 복잡 충돌 메시다(앞에서 만든 것). 0이면 없다.
    uint64 complex = 0;
    // 충돌 LOD다.
    int32 lodForCollision = 0;
    // LOD마다 y 배율이다. 0이면 그 LOD가 없다.
    double scaleY[2] = {1.0, 0.0};
    bool hasBox = true;
    // 물리가 거부하는 껍질(한 점) 하나를 상자 뒤에 둔다.
    bool hasBadHull = false;
    CollisionComplexity complexity = CollisionComplexity::Default;
    const char* profile = "";
};

// 메시를 한쪽 끝만 높인 비탈로 늘이는 값이다. 윗면은 x에 비례해 오른다.
inline SplineMeshParams SlopeParams() noexcept {
    SplineMeshParams params;
    params.endPos = Vec3d(SlopeLength, 0.0, SlopeHeight);
    params.startTangent = params.endPos;
    params.endTangent = params.endPos;
    return params;
}

struct SplineCookScene {
    // 만들고 있는 메시다(앞의 메시를 복잡 충돌 메시로 찾는다).
    struct BuiltMesh {
        uint64 id = 0;
        ObjectHandle asset{};
    };

    explicit SplineCookScene(const char* tag) noexcept
        : root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          built(env.allocator), warnings(env.allocator), profile(env.allocator),
          level(env.allocator), cooker(env.allocator) {
    }

    // 메시들을 저장하고 집합을 연다. 복잡 충돌 메시는 쓰는 메시보다 앞에 둔다.
    bool Start(Span<const SplineCookMesh> meshes) noexcept {
        if (!env.Ready() || !runtime.started || !root.made || !project.ready ||
            !RegisterWorldIntegrationTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules)) {
            return false;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        Array<RootRef<Package>> packages(env.allocator);
        bool made = registered.IsOk();
        for (const SplineCookMesh& mesh : meshes) {
            made = made && AddMesh(mesh, packages);
        }

        built.Clear();
        packages.Clear();
        if (!made || !project.Rebuild()) {
            return false;
        }

        registration = Move(registered.Value());
        auto opened = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator,
                                                           SaveConfig(env, project, hooks));
        if (!opened || !opened.Value()->Initialize() || !lock.Acquire(project.layout, 0) ||
            !profile.id.TryAssign("Windows")) {
            return false;
        }

        set = Move(opened.Value());
        level.id = FixedId(SplineCookLevelId);
        return true;
    }

    // 메시 패키지 하나를 만들어 프로젝트에 둔다.
    bool AddMesh(const SplineCookMesh& desc, Array<RootRef<Package>>& packages) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(desc.id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle owner = package.Value().Handle();
        const ObjectHandle asset = Make<StaticMesh>(registry, IdOf<StaticMesh>(), owner, "");
        MemoryBulkSource bulk(env.allocator);
        MeshSource quad(env.allocator);
        if (asset.IsNull() || !packages.TryPushBack(Move(package.Value())) ||
            !mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        const bool filled = WithBorrow<StaticMesh>(registry, asset, [&](StaticMesh& mesh) noexcept {
            return Fill(desc, quad, bulk, asset, mesh);
        });
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &bulk;
        const Array<uint8> bytes = Write(env.allocator, registry, owner, options);
        const bool listed = built.TryPushBack(BuiltMesh{desc.id, asset}).IsOk();
        char file[32];
        (void)snprintf(file, sizeof(file), "Mesh%llu.rasset",
                       static_cast<unsigned long long>(desc.id));
        return listed && filled && !bytes.IsEmpty() && project.files.AddFile(file, bytes.View());
    }

    bool Fill(const SplineCookMesh& desc, const MeshSource& quad, MemoryBulkSource& bulk,
              ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        bool filled = registry.AddElement(access, asset, mesh.materialSlots).IsOk();
        for (const double scale : desc.scaleY) {
            if (scale == 0.0) {
                continue;
            }

            StaticMeshSourceLod lod(env.allocator);
            lod.hasSource = true;
            lod.build.buildScale = Vec3d(1.0, scale, 1.0);
            filled = filled && quad.Store(bulk, env.names, lod.source).IsOk() &&
                     mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
        }

        if (desc.hasBox) {
            CollisionBox box;
            box.center = Vec3d(QuadSide * 0.5, QuadSide * 0.5, 0.0);
            box.size = Vec3d(QuadSide, QuadSide, QuadBoxHalfHeight * 2.0);
            filled = filled && mesh.simpleCollision.boxes.TryPushBack(box).IsOk();
        }

        if (desc.hasBadHull) {
            ConvexGeometry geometry(env.allocator);
            CollisionConvex convex;
            filled = filled && geometry.vertices.TryResize(4).IsOk() &&
                     StoreConvexGeometry(geometry, bulk, convex).IsOk() &&
                     mesh.simpleCollision.convexes.TryPushBack(convex).IsOk();
        }

        mesh.lodForCollision = desc.lodForCollision;
        mesh.complexity = desc.complexity;
        filled = filled && mesh.defaultCollision.profileName.TryAssign(desc.profile).IsOk();
        if (desc.complex != 0) {
            filled = filled && SetComplex(desc.complex, asset, mesh);
        }

        return filled;
    }

    // 앞에서 만든 패키지의 메시를 복잡 충돌 메시로 단다.
    bool SetComplex(uint64 id, ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env.source;
        for (const BuiltMesh& mine : built) {
            if (mine.id == id) {
                return registry
                    .SetReference(registry.OwnerAccess(), asset, mesh.complexCollisionMesh,
                                  mine.asset)
                    .IsOk();
            }
        }

        return false;
    }

    // 열린 메시를 고쳐 저장한다. 색인의 지문이 바뀐다.
    template <class Fn>
    bool EditMesh(uint64 id, Fn&& fn) noexcept {
        if (set->Find(FixedId(id)) == nullptr && !set->Open(FixedId(id))) {
            return false;
        }

        const ObjectHandle asset = RepresentativeOf(*set, id);
        return !asset.IsNull() &&
               WithBorrow<StaticMesh>(set->Registry(), asset,
                                      [&](StaticMesh& mesh) noexcept {
                                          fn(mesh);
                                          return true;
                                      }) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    // 메시 id를 비탈로 휘는 컴포넌트를 게임 World에 둔다.
    ObjectHandle AddSpline(uint64 id) noexcept {
        const ObjectHandle handle = runtime.Add();
        bool ready = !handle.IsNull();
        ready = ready && WithSpline(handle, [&](SplineMeshComponent& mesh) noexcept {
                    SoftObjectRef<StaticMesh> reference(env.allocator);
                    CHECK(reference.TryAssign(FixedId(id), {}));
                    CHECK(mesh.SetStaticMesh(reference));
                    CHECK(mesh.SetSpline(SlopeParams()));
                });
        return ready ? handle : ObjectHandle{};
    }

    template <class Fn>
    bool WithSpline(ObjectHandle handle, Fn&& fn) noexcept {
        return runtime.world->With<SplineMeshComponent>(handle, fn).IsOk();
    }

    LevelComponentCookInput Input(ObjectHandle node) noexcept {
        row = LevelComponentCookRow{};
        row.type = GeneratedType<SplineMeshComponent>::Id();
        LevelComponentCookInput input;
        input.row = &row;
        input.rowIndex = LevelComponentDataNoRow;
        input.cookerType = row.type;
        input.registry = &runtime.world->Objects();
        input.access = runtime.world->Access();
        input.node = node;
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &project.index;
        return input;
    }

    // 레벨을 쿠킹하는 문맥이다. 경고와 진단은 비운다.
    CookContext Context(CookDependencyOpener* opener) noexcept {
        warnings.Clear();
        failure = AssetDiagnostic{};
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.entry = &level;
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.failure = &failure;
        context.warnings = &warnings;
        context.dependencies = opener;
        return context;
    }

    // node의 행을 쿠커로 바로 쿠킹한다.
    Result<void> Cook(ObjectHandle node, Array<uint8>& out) noexcept {
        out.Clear();
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context = Context(&opener);
        const LevelComponentCookInput input = Input(node);
        ObjectAccessScope scope(input.access);
        if (auto cooked = cooker.CookComponent(context, input, out); !cooked || out.IsEmpty()) {
            return cooked;
        }

        return cooker.ReportCooked(context, input, out.View());
    }

    // 행 너겟이 적중한 쿠킹처럼 알리기만 한다.
    Result<void> Report(ObjectHandle node, Span<const uint8> bytes) noexcept {
        CookContext context = Context(nullptr);
        const LevelComponentCookInput input = Input(node);
        ObjectAccessScope scope(input.access);
        return cooker.ReportCooked(context, input, bytes);
    }

    // node의 행 너겟 키 입력의 해시다.
    ContentHash Key(ObjectHandle node) noexcept {
        NuggetKeyWriter writer;
        const LevelComponentCookInput input = Input(node);
        ObjectAccessScope scope(input.access);
        const bool written = cooker.WriteComponentKey(writer, input).IsOk();
        auto key = writer.Finish();
        CHECK(written && key);
        return key ? key.Value() : ContentHash{};
    }

    // 메시를 쿠킹하고 실행 중 로드처럼 읽는다. 쿠킹한 메시가 주는 값 그대로다.
    bool LoadCookedMesh(uint64 id, StaticMeshLoadInfo& info) noexcept {
        auto entry = project.index.FindById(FixedId(id));
        if (!entry || (set->Find(FixedId(id)) == nullptr && !set->Open(FixedId(id)))) {
            return false;
        }

        const EditorPackageInfo* opened = set->Find(FixedId(id));
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        MemoryPackageSink sink(env.allocator);
        Array<CookDiagnostic> meshWarnings(env.allocator);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.package = opened->package;
        context.entry = entry.Value();
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = opened->store;
        context.sink = &sink;
        context.failure = &failure;
        context.warnings = &meshWarnings;
        context.dependencies = &opener;
        const StaticMeshCookProcessor processor;
        if (!processor.Cook(context)) {
            return false;
        }

        UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(env, ++loads);
        LoadedCookedLevel loaded;
        if (registry.Get() == nullptr || !LoadCooked(env, *registry, sink.Bytes(), loaded)) {
            return false;
        }

        const StaticMesh* mesh = Pointer<StaticMesh>(*registry, loaded.asset);
        const Package* package = Pointer<Package>(*registry, loaded.package);
        return mesh != nullptr && package != nullptr &&
               ReadStaticMeshLoadInfo(*mesh, package, info).IsOk();
    }

    // 게임 World에서 (x, y)의 세로 광선이 맞은 높이다. 삼각형의 앞면이 어느 쪽이든 찾게 위아래로
    // 쏜다. 맞지 않으면 거짓이다.
    bool HeightAt(double x, double y, bool complex, double& height) noexcept {
        constexpr double Reach = 2000.0;
        QueryParams params;
        params.traceComplex = complex;
        const QueryFilter filter = QueryFilter::ByChannel(CollisionChannel::Visibility);
        HitResult hit;
        const Vec3d top(x, y, Reach);
        const Vec3d bottom(x, y, -Reach);
        const bool found = LineTraceFirst(*runtime.world, top, bottom, filter, params, hit) ||
                           LineTraceFirst(*runtime.world, bottom, top, filter, params, hit);
        height = hit.impactPoint.z;
        return found;
    }

    AssetEnv env;
    SplineMeshWorld runtime;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    Array<BuiltMesh> built;
    LevelComponentCookRow row;
    Array<CookDiagnostic> warnings;
    AssetDiagnostic failure;
    TargetProfile profile;
    AssetIndexEntry level;
    SplineMeshCollisionCooker cooker;
    uint64 loads = 0;
};

} // namespace rocks::test::spline_mesh_cook
