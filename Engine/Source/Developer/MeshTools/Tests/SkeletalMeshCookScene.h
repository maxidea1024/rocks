#pragma once

#include "SkinnedMeshTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>

// 스킨 메시 쿠킹 처리기 시험이 함께 쓰는 장면이다: 에디터 패키지의 스킨 메시 하나를 만들고 쿠킹한
// 뒤 다시 로드한다.
//
// 사용 예:
//   CookScene scene;
//   REQUIRE(scene.ready && scene.Make(1));
//   SkeletalMeshCookProcessor processor;
//   CookOut out(scene.allocator);
//   Loaded loaded;
//   const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
namespace rocks::test::skeletal_mesh_cook_test {

using namespace rocks::skinned_mesh_test;

// 시험 메시의 본 수다(사슬 — 정점은 모두 본 1에 붙는다).
inline constexpr uint32 TestBones = 2;

inline AssetId MeshId(uint64 seed) noexcept {
    return AssetId{Guid{0x534b4d4553480000ull, seed}};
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

// 스킨 원본(사각형, 모든 정점 본 1)을 만든다.
inline bool BuildSkinnedQuad(MeshSource& quad) noexcept {
    return mesh_source_test::BuildQuad(quad) && RigidWeights(quad, 1) != MeshNoAttribute;
}

// 스킨 사각형에 가중치 프로필 Cloth(모든 정점 본 0), 위치 morph Smile(정점 1 z + 5), 법선만 있는
// morph Blink(코너 2 법선 변화)를 더한다.
inline bool BuildRiggedQuad(MeshSource& quad) noexcept {
    if (!BuildSkinnedQuad(quad)) {
        return false;
    }

    const uint32 cloth = AddWeights(quad, "SkinWeights-Cloth");
    for (uint32 vertex = 0; cloth != MeshNoAttribute && vertex < 4; ++vertex) {
        const BoneInfluence influence{0, BoneWeightTotal};
        if (!SetWeights(quad, cloth, vertex, Span<const BoneInfluence>(&influence, 1))) {
            return false;
        }
    }

    const uint32 smile = AddSparse(quad, MeshElement::Vertex, "Morph-Smile");
    const uint32 blink = AddSparse(quad, MeshElement::Corner, "MorphNormal-Blink");
    return cloth != MeshNoAttribute && smile != MeshNoAttribute && blink != MeshNoAttribute &&
           quad.SetSparseValue(smile, 1, Vec3(0.0f, 0.0f, 5.0f)).IsOk() &&
           quad.SetSparseValue(blink, 2, Vec3(0.0f, 0.5f, 0.0f)).IsOk();
}

// Mesh 타입을 등록한 패키지 정책 Registry 둘(에디터·쿠킹 로드)과 에디터 패키지 하나다.
struct CookScene {
    explicit CookScene(StringView backend = "D3D12") noexcept
        : types(allocator), registration(types, allocator), names(allocator), sourceBulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x534b4d4bull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x534b4d4bull, 2}, options);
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
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext EditorAccess() const noexcept {
        return editor->OwnerAccess();
    }

    // 새 에디터 패키지 id에 원본 LOD lodCount개(스킨 사각형, 축소 없음)·슬롯 slots개·본
    // TestBones개의 스킨 메시를 만든다.
    bool Make(uint64 id, uint32 lodCount = 1, uint32 slots = 1) noexcept {
        package.Reset();
        asset = MeshId(id);
        auto made = NewPackage(*editor, EditorAccess(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<SkeletalMesh>(EditorAccess(), TypeIdOf<SkeletalMesh>(),
                                                       package.Handle(), "");
        if (!created) {
            return false;
        }

        mesh = created.Value().Handle();
        MeshSource quad(allocator);
        if (!BuildSkinnedQuad(quad)) {
            return false;
        }

        return Edit([&](SkeletalMesh& value) noexcept {
            for (uint32 slot = 0; slot < slots; ++slot) {
                if (!editor->AddElement(EditorAccess(), mesh, value.materialSlots)) {
                    return false;
                }
            }

            if (!ChainBones(names, TestBones, value.bones)) {
                return false;
            }

            for (uint32 index = 0; index < lodCount; ++index) {
                SkeletalMeshSourceLod lod(allocator);
                lod.hasSource = true;
                lod.reduction.percentTriangles = 1.0f;
                lod.reduction.percentVertices = 1.0f;
                if (!quad.Store(sourceBulk, names, lod.source) ||
                    !value.sourceLods.TryPushBack(Move(lod))) {
                    return false;
                }
            }

            return true;
        });
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<SkeletalMesh>(EditorAccess(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 에디터 객체가 쿠킹 전 값 그대로인지다(renderData 비어 있음·minLod).
    bool EditorUntouched(int32 minLod = 0) noexcept {
        return Edit([&](SkeletalMesh& value) noexcept {
            return value.renderData.lods.IsEmpty() && value.renderData.sphereRadius == 0.0 &&
                   value.renderData.inverseBindMatrices.IsEmpty() &&
                   value.minLod.defaultValue == minLod;
        });
    }

    Result<void> Cook(const SkeletalMeshCookProcessor& processor, CookOut& out,
                      NuggetCache* nuggets = nullptr, bool verify = false) noexcept {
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
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        context.sink = sinkOverride != nullptr ? sinkOverride : &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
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

    const SkeletalMesh* LoadedMesh(const Loaded& loaded) noexcept {
        auto borrowed = cooked->Resolve<SkeletalMesh>(cooked->OwnerAccess(), loaded.mesh);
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
    TargetProfile profile;
    AssetIndexEntry entry;
    // 있으면 쿠킹 패키지를 이 sink에 쓴다(쓰기 실패 시험).
    PackageSink* sinkOverride = nullptr;
    bool ready = false;
};

// 쿠킹·로드해 메시를 돌려준다(실패하면 null). 로드한 메시는 ValidateSkeletalMesh와 LOD마다
// ValidateSkinnedRenderLodBulk를 통과해야 하고, inverse-bind bulk는 본 수 × 64 byte다(LOD가 없는
// 메시는 bulk도 없다).
inline const SkeletalMesh* CookAndLoad(CookScene& scene, const SkeletalMeshCookProcessor& processor,
                                       CookOut& out, Loaded& loaded) noexcept {
    if (!scene.Cook(processor, out) || !scene.Load(out.sink.Bytes(), loaded)) {
        return nullptr;
    }

    const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
    const Package* package = scene.LoadedPackage(loaded);
    if (mesh == nullptr || package == nullptr || !ValidateSkeletalMesh(*mesh, scene.allocator)) {
        return nullptr;
    }

    for (usize index = 0; index < mesh->renderData.lods.Size(); ++index) {
        const SkinnedRenderLod& lod = mesh->renderData.lods[index];
        Span<const uint8> bytes;
        if (!lod.data.IsEmpty()) {
            auto read = package->BulkBytes(lod.data);
            if (!read) {
                return nullptr;
            }

            bytes = read.Value();
        }

        if (!ValidateSkinnedRenderLodBulk(lod, static_cast<uint32>(index), mesh->clothing, bytes)) {
            return nullptr;
        }
    }

    if (mesh->renderData.lods.IsEmpty()) {
        return mesh->renderData.inverseBindMatrices.IsEmpty() ? mesh : nullptr;
    }

    auto binds = package->BulkBytes(mesh->renderData.inverseBindMatrices);
    if (!binds ||
        binds.Value().Size() != mesh->bones.bones.Size() * SkinnedInverseBindMatrixBytes) {
        return nullptr;
    }

    return mesh;
}

} // namespace rocks::test::skeletal_mesh_cook_test
