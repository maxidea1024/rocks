#pragma once

#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialModule.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/StaticMeshBoundsBuild.h>
#include <MeshTools/StaticMeshCook.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Physics/PhysicsShapeCook.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>

// 정적 메시 쿠킹 처리기 시험이 함께 쓰는 장면이다: 에디터 패키지의 정적 메시 하나(와 다른 패키지의
// 메시 하나)를 만들고 쿠킹한 뒤 다시 로드한다.
//
// 사용 예:
//   CookScene scene;
//   REQUIRE(scene.ready && scene.Make(1));
//   StaticMeshCookProcessor processor;
//   CookOut out(scene.allocator);
//   Loaded loaded;
//   const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
namespace rocks::test::static_mesh_cook_test {

inline AssetId MeshId(uint64 seed) noexcept {
    return AssetId{Guid{0x4d45534843000000ull, seed}};
}

struct CookOut {
    explicit CookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

struct Loaded {
    RootRef<Object> root;
    ObjectHandle package{};
    ObjectHandle mesh{};
};

// Mesh 타입을 등록한 패키지 정책 Registry 둘(에디터·쿠킹 로드)과 에디터 패키지 하나다.
struct CookScene {
    explicit CookScene(StringView backend = "D3D12") noexcept
        : types(allocator), registration(types, allocator), names(allocator), sourceBulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() &&
                RegisterMaterialTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4d45534bull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x4d45534bull, 2}, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows"));
        if (!backend.IsEmpty()) {
            String name(allocator);
            ready = ready && static_cast<bool>(name.TryAssign(backend)) &&
                    static_cast<bool>(profile.graphicsBackends.TryPushBack(Move(name)));
        }
    }

    ~CookScene() noexcept {
        package.Reset();
        otherPackage.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext EditorAccess() const noexcept {
        return editor->OwnerAccess();
    }

    // 새 에디터 패키지 id에 원본 LOD lodCount개(원본 있음 — 사각형)의 정적 메시를 만든다.
    bool Make(uint64 id, uint32 lodCount = 1) noexcept {
        package.Reset();
        asset = MeshId(id);
        auto made = NewPackage(*editor, EditorAccess(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<StaticMesh>(EditorAccess(), TypeIdOf<StaticMesh>(),
                                                     package.Handle(), "");
        if (!created) {
            return false;
        }

        mesh = created.Value().Handle();
        MeshSource quad(allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        return Edit([&](StaticMesh& value) noexcept {
            // 슬롯 하나(importedSlotName None — 묶음의 None 이름과 맞는다, 대체 경고 없음).
            if (!editor->AddElement(EditorAccess(), mesh, value.materialSlots)) {
                return false;
            }

            for (uint32 index = 0; index < lodCount; ++index) {
                StaticMeshSourceLod lod(allocator);
                lod.hasSource = true;
                if (!quad.Store(sourceBulk, names, lod.source) ||
                    !value.sourceLods.TryPushBack(Move(lod))) {
                    return false;
                }
            }

            return true;
        });
    }

    // convex 원소 하나를 더한다(점은 원본 bulk — 물리 쿠킹 형상 시험, PhysicsModule 7.1.30절
    // PH6e3b).
    bool AddConvex(Span<const Vec3d> points, const Transform& transform) noexcept {
        ConvexGeometry geometry(allocator);
        if (!geometry.vertices.TryAppend(points)) {
            return false;
        }

        CollisionConvex convex;
        convex.transform = transform;
        if (!StoreConvexGeometry(geometry, sourceBulk, convex)) {
            return false;
        }

        return Edit([&](StaticMesh& value) noexcept {
            return value.simpleCollision.convexes.TryPushBack(convex).IsOk();
        });
    }

    // complex 충돌 메시 시험의 다른 에디터 패키지 메시다(PhysicsModule 7.1.30절 PH6e5a): 사각형
    // 원본 LOD scales.Size()개, LOD i의 buildScale은 scales[i](균일)다.
    bool MakeOther(uint64 id, Span<const double> scales) noexcept {
        otherPackage.Reset();
        otherAsset = MeshId(id);
        auto made = NewPackage(*editor, EditorAccess(), otherAsset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        otherPackage = Move(made.Value());
        auto created = editor->NewObject<StaticMesh>(EditorAccess(), TypeIdOf<StaticMesh>(),
                                                     otherPackage.Handle(), "");
        if (!created) {
            return false;
        }

        otherMesh = created.Value().Handle();
        MeshSource quad(allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        return EditOther([&](StaticMesh& value) noexcept {
            if (!editor->AddElement(EditorAccess(), otherMesh, value.materialSlots)) {
                return false;
            }

            for (const double scale : scales) {
                StaticMeshSourceLod lod(allocator);
                lod.hasSource = true;
                lod.build.buildScale = Vec3d(scale, scale, scale);
                if (!quad.Store(otherBulk, names, lod.source) ||
                    !value.sourceLods.TryPushBack(Move(lod))) {
                    return false;
                }
            }

            return true;
        });
    }

    // 다른 에디터 패키지의 높이 텍스처다: R32F, width × height. heights가 비면 원본이 없다.
    bool MakeHeightTexture(uint64 id, uint32 width, uint32 height,
                           Span<const float> heights) noexcept {
        otherPackage.Reset();
        otherAsset = MeshId(id);
        auto made = NewPackage(*editor, EditorAccess(), otherAsset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        otherPackage = Move(made.Value());
        auto created = editor->NewObject<Texture2D>(EditorAccess(), TypeIdOf<Texture2D>(),
                                                    otherPackage.Handle(), "");
        if (!created) {
            return false;
        }

        otherTexture = created.Value().Handle();
        return SetHeights(width, height, heights);
    }

    bool SetHeights(uint32 width, uint32 height, Span<const float> heights) noexcept {
        return EditTexture([&](Texture2D& value) noexcept {
            value.srgb = 0;
            value.source = TextureSource{};
            if (heights.IsEmpty()) {
                return true;
            }

            auto bulk = otherBulk.AddCopy(Span<const uint8>(
                reinterpret_cast<const uint8*>(heights.Data()), heights.Size() * sizeof(float)));
            if (!bulk) {
                return false;
            }

            value.source.format = TextureSourceFormat::R32F;
            value.source.sizeX = width;
            value.source.sizeY = height;
            value.source.numSlices = 1;
            value.source.bulk = bulk.Value();
            return true;
        });
    }

    template <class Fn>
    bool EditTexture(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<Texture2D>(EditorAccess(), otherTexture);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 메시의 displacementMaps[slot]을 둔다(모자란 앞자리는 빈 값으로 채운다).
    bool SetDisplacement(uint32 slot, ObjectHandle texture, float magnitude,
                         float center) noexcept {
        return Edit([&](StaticMesh& value) noexcept {
            while (value.displacementMaps.Size() <= slot) {
                if (!editor->AddElement(EditorAccess(), mesh, value.displacementMaps)) {
                    return false;
                }
            }

            MeshDisplacementMap& map = value.displacementMaps[slot];
            map.magnitude = magnitude;
            map.center = center;
            return editor
                ->SetElementReference(EditorAccess(), mesh, value.displacementMaps, slot,
                                      map.texture, texture)
                .IsOk();
        });
    }

    // 같은 패키지의 다른 StaticMesh(대표 메시의 하위 객체 Collision — 패키지당 대표 에셋 하나)다:
    // 사각형 원본 LOD 하나, buildScale scale(균일).
    ObjectHandle MakeSibling(double scale) noexcept {
        auto created = editor->NewObject<StaticMesh>(EditorAccess(), TypeIdOf<StaticMesh>(), mesh,
                                                     "Collision");
        MeshSource quad(allocator);
        if (!created || !mesh_source_test::BuildQuad(quad)) {
            return ObjectHandle{};
        }

        const ObjectHandle sibling = created.Value().Handle();
        auto borrowed = editor->ResolveForWrite<StaticMesh>(EditorAccess(), sibling);
        if (!borrowed) {
            return ObjectHandle{};
        }

        auto value = borrowed.Value().Get();
        if (!value || !editor->AddElement(EditorAccess(), sibling, value.Value()->materialSlots)) {
            return ObjectHandle{};
        }

        StaticMeshSourceLod lod(allocator);
        lod.hasSource = true;
        lod.build.buildScale = Vec3d(scale, scale, scale);
        if (!quad.Store(sourceBulk, names, lod.source) ||
            !value.Value()->sourceLods.TryPushBack(Move(lod))) {
            return ObjectHandle{};
        }

        return sibling;
    }

    template <class Fn>
    bool EditOther(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(EditorAccess(), otherMesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 메시의 complexCollisionMesh를 target으로 둔다.
    bool SetComplex(ObjectHandle target) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(EditorAccess(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value &&
               editor
                   ->SetReference(EditorAccess(), mesh, value.Value()->complexCollisionMesh, target)
                   .IsOk();
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(EditorAccess(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 에디터 객체가 쿠킹 전 값 그대로인지다(renderData 비어 있음·플랫폼 값).
    bool EditorUntouched(int32 minLod = 0, int32 lodForCollision = 0) noexcept {
        return Edit([&](StaticMesh& value) noexcept {
            return value.renderData.lods.IsEmpty() && value.renderData.sphereRadius == 0.0 &&
                   !value.cookedCollision.IsPresent() && value.cookedCollision.convexes.IsEmpty() &&
                   value.minLod.defaultValue == minLod &&
                   value.numStreamedLods.defaultValue == StaticMeshGroupStreamedLods &&
                   value.lodForCollision == lodForCollision;
        });
    }

    // 메시를 쿠킹하는 문맥이다. out과 opener보다 오래 쓰지 않는다.
    CookContext MakeContext(CookOut& out, CookDependencyOpener* dependencies) noexcept {
        entry.id = asset;
        CookContext context;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = EditorAccess();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.dependencies = dependencies;
        return context;
    }

    Result<void> Cook(const StaticMeshCookProcessor& processor, CookOut& out,
                      NuggetCache* nuggets = nullptr, bool verify = false,
                      CookDependencyOpener* dependencies = nullptr) noexcept {
        CookContext context = MakeContext(out, dependencies);
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    bool Load(Span<const uint8> bytes, Loaded& out) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return false;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                         cooked->OwnerAccess(), options);
        if (!made) {
            return false;
        }

        UniquePtr<PackageLoadState> state = Move(made.Value());
        if (!state->Prepare(Move(copy), nullptr)) {
            return false;
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {state.Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return false;
        }

        out.root = Move(roots[0]);
        out.package = handles[0];
        auto child = cooked->FindChild(cooked->OwnerAccess(), out.package, "");
        out.mesh = child ? child.Value() : ObjectHandle{};
        return !out.mesh.IsNull();
    }

    const StaticMesh* LoadedMesh(const Loaded& loaded) noexcept {
        auto borrowed = cooked->Resolve<StaticMesh>(cooked->OwnerAccess(), loaded.mesh);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    const Package* LoadedPackage(const Loaded& loaded) noexcept {
        auto borrowed = cooked->Resolve<Package>(cooked->OwnerAccess(), loaded.package);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    ObjectHandle mesh{};
    AssetId asset{};
    MemoryBulkSource sourceBulk;
    RootRef<Package> otherPackage;
    ObjectHandle otherMesh{};
    ObjectHandle otherTexture{};
    AssetId otherAsset{};
    MemoryBulkSource otherBulk{allocator};
    TargetProfile profile;
    AssetIndexEntry entry;
    bool ready = false;
};

// 쿠킹·로드해 메시를 돌려준다(실패하면 null). 로드한 메시는 ValidateStaticMesh를 통과해야 한다.
inline const StaticMesh* CookAndLoad(CookScene& scene, const StaticMeshCookProcessor& processor,
                                     CookOut& out, Loaded& loaded) noexcept {
    if (!scene.Cook(processor, out) || !scene.Load(out.sink.Bytes(), loaded)) {
        return nullptr;
    }

    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* package = scene.LoadedPackage(loaded);
    if (mesh == nullptr || package == nullptr ||
        !ValidateStaticMesh(*mesh, *package, scene.allocator)) {
        return nullptr;
    }

    for (usize index = 0; index < mesh->renderData.lods.Size(); ++index) {
        const StaticMeshRenderLod& lod = mesh->renderData.lods[index];
        if (lod.data.IsEmpty()) {
            continue;
        }

        auto bytes = package->BulkBytes(lod.data);
        if (!bytes || !ValidateStaticMeshIndices(lod, static_cast<uint32>(index), bytes.Value())) {
            return nullptr;
        }
    }

    return mesh;
}

// code인 경고 수다.
inline usize CountWarnings(const CookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == code && warning.warning ? 1 : 0;
    }

    return count;
}

// 시험 장면의 다른 패키지를 여는 의존 opener다(쿠킹 실행기의 EditorDependencyOpener 자리 — 패키지는
// 이미 Registry에 있고 Open은 그 handle을 준다, bulk 원본은 Open 뒤에만 준다).
class SceneDependencies final : public CookDependencyOpener {
public:
    explicit SceneDependencies(CookScene& scene) noexcept : scene_(scene) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        (void)failure;
        if (id != scene_.otherAsset) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        ++opens;
        return Result<ObjectHandle>::Success(scene_.otherPackage.Handle());
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        return opens != 0 && id == scene_.otherAsset ? &scene_.otherBulk : nullptr;
    }

    uint32 opens = 0;

private:
    CookScene& scene_;
};

// 장면의 메시 패키지도 여는 의존 opener다. 나머지는 others가 연다.
class SceneMeshDependencies final : public CookDependencyOpener {
public:
    SceneMeshDependencies(CookScene& scene, CookDependencyOpener& others) noexcept
        : scene_(scene), others_(others) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        return id == scene_.asset ? Result<ObjectHandle>::Success(scene_.package.Handle())
                                  : others_.Open(id, failure);
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        return id == scene_.asset ? &scene_.sourceBulk : others_.BulkSource(id);
    }

private:
    CookScene& scene_;
    CookDependencyOpener& others_;
};

// 장면의 메시를 쿠킹하지 않고 상자만 구한다. 쿠킹하는 에셋이 없는 문맥이다(entry가 null).
inline Result<MeshBuildBounds> BuildSceneBounds(CookScene& scene, CookDependencyOpener& opener,
                                                AssetDiagnostic* failure = nullptr) noexcept {
    CookContext context;
    context.allocator = &scene.allocator;
    context.registry = scene.editor.Get();
    context.access = scene.EditorAccess();
    context.profile = &scene.profile;
    context.failure = failure;
    context.dependencies = &opener;
    return BuildStaticMeshBounds(context, scene.asset);
}

} // namespace rocks::test::static_mesh_cook_test
