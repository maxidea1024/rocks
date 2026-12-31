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
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 스킨 메시 쿠킹 처리기 시험이 함께 쓰는 장면이다: 에디터 패키지의 스킨 메시 하나를 만들고 쿠킹한
// 뒤 다시 로드한다. AddCape는 천 하나를 더한다.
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
                   value.renderData.samplingRegions.IsEmpty() &&
                   value.minLod.defaultValue == minLod;
        });
    }

    CookContext MakeContext(CookOut& out) noexcept {
        entry.id = asset;
        CookContext context;
        context.allocator = cookAllocator != nullptr ? cookAllocator : &allocator;
        context.registry = editor.Get();
        context.access = EditorAccess();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.sink = sinkOverride != nullptr ? sinkOverride : &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.dependencies = dependencies;
        return context;
    }

    Result<void> Cook(const SkeletalMeshCookProcessor& processor, CookOut& out,
                      NuggetCache* nuggets = nullptr, bool verify = false) noexcept {
        CookContext context = MakeContext(out);
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    // 쿠킹한 메시를 로드한다. 스켈레톤처럼 이 장면이 로드하지 않는 패키지의 참조는 비운다.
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
        Array<PackageUnresolvedImport> unresolved(allocator);
        PackageInstantiateOptions instantiate;
        instantiate.imports = PackageImportPolicy::NullMissing;
        instantiate.unresolved = &unresolved;
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1),
                                 instantiate, Span<ObjectHandle>(handles), nullptr) ||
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
    // 있으면 처리기가 이것으로 할당한다(할당 실패 시험).
    Allocator* cookAllocator = nullptr;
    // 있으면 처리기가 의존 패키지를 이것으로 연다.
    CookDependencyOpener* dependencies = nullptr;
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

inline usize CountWarnings(const CookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == code && warning.warning ? 1 : 0;
    }

    return count;
}

inline bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 천 시험 격자다(LOD 0은 3 × 3 간격 50cm — 렌더 사각형 100 × 100을 덮는다, LOD 1은 2 × 2 간격
// 100cm). 움직이는 정점의 MaxDistance는 CapeMaxDistance, 행 0은 0(고정)이다.
inline constexpr uint32 CapeLod0Side = 3;
inline constexpr float CapeLod0Spacing = 50.0f;
inline constexpr uint32 CapeLod1Side = 2;
inline constexpr float CapeLod1Spacing = 100.0f;
inline constexpr float CapeMaxDistance = 10.0f;
// 원본 bone 영향 칸 수다(정점 0만 칸 둘 — 가중 1, 0 — 이라 쿠킹 정규화가 하나로 줄인다).
inline constexpr uint32 CapeSourceInfluences = 2;

// side × side 격자(xy 평면, 법선 +z)를 채운다. 정점마다 쓰는 본 0번이다.
inline void CapeGrid(ClothSimMesh& mesh, uint32 side, float spacing) noexcept {
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            (void)mesh.positions.TryPushBack(Vec3(x * spacing, y * spacing, 0.0f));
            (void)mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
            ClothVertexBones bones;
            bones.influenceCount = mesh.boneData.IsEmpty() ? CapeSourceInfluences : 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            bones.boneIndices[1] = 1;
            (void)mesh.boneData.TryPushBack(bones);
        }
    }

    for (uint32 y = 0; y + 1 < side; ++y) {
        for (uint32 x = 0; x + 1 < side; ++x) {
            const uint32 corner = y * side + x;
            const uint32 triangle[] = {corner,     corner + 1,        corner + side,
                                       corner + 1, corner + side + 1, corner + side};
            for (const uint32 index : triangle) {
                (void)mesh.indices.TryPushBack(index);
            }
        }
    }

    mesh.maxBoneWeights = CapeSourceInfluences;
}

// 한 줄 위 세 점과 삼각형 하나다(퇴화 — 영향 하나 매핑이 0 칸을 남긴다).
inline void CapeDegenerate(ClothSimMesh& mesh) noexcept {
    for (uint32 vertex = 0; vertex < 3; ++vertex) {
        (void)mesh.positions.TryPushBack(Vec3(vertex * CapeLod0Spacing, 0.0f, 0.0f));
        (void)mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        (void)mesh.boneData.TryPushBack(bones);
        (void)mesh.indices.TryPushBack(vertex);
    }

    mesh.maxBoneWeights = 1;
}

// 칠한 map 하나를 더한다(앞 fixed개 정점은 0, 나머지는 value).
inline void CapePaint(ClothingLod& lod, Allocator& allocator, ClothWeightTarget target,
                      bool enabled, usize fixed, float value) noexcept {
    ClothWeightMap map(allocator);
    map.target = target;
    map.enabled = enabled;
    for (usize vertex = 0; vertex < lod.simMesh.positions.Size(); ++vertex) {
        (void)map.values.TryPushBack(vertex < fixed ? 0.0f : value);
    }

    (void)lod.weightMaps.TryPushBack(Move(map));
}

// AddCape가 원본 LOD lod(전체 lodCount)에 넣는 lodMap 값이다: 첫 LOD는 천 LOD 0, 마지막 LOD는 천
// LOD 1(LOD가 하나면 0), 그 사이는 ClothNoLod(바인딩 없음 — 천 LOD 하나를 메시 LOD 둘에 묶지
// 않는다).
inline int32 CapeLodMapValue(usize lod, usize lodCount) noexcept {
    if (lod == 0) {
        return 0;
    }

    return lod + 1 == lodCount ? 1 : ClothNoLod;
}

// 천 Cape 하나를 더하고 lodMap 값이 ClothNoLod가 아닌 원본 LOD마다 섹션 0을 바인딩한다(lodMap은
// CapeLodMapValue). LOD 0은 영향 다섯, 켠 MaxDistance map과 꺼진 TetherStiffness map이고, 자기
// 충돌 구를 켠다. 쓰는 본은 본 1과 없는 이름(Warning ClothBoneMissing)이다. degenerate면 LOD 1이
// 퇴화 삼각형 하나다.
inline bool AddCape(CookScene& scene, bool degenerate = false) noexcept {
    const Name missing = scene.names.TryIntern("NoSuchBone").Value();
    return scene.Edit([&](SkeletalMesh& value) noexcept {
        auto added = scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.clothing);
        if (!added) {
            return false;
        }

        ClothingData& cloth = value.clothing[added.Value()];
        cloth.name = scene.names.TryIntern("Cape").Value();
        cloth.config.useSelfCollisionSpheres = true;
        ClothingLod lod0(scene.allocator);
        CapeGrid(lod0.simMesh, CapeLod0Side, CapeLod0Spacing);
        lod0.useMultipleInfluences = true;
        CapePaint(lod0, scene.allocator, ClothWeightTarget::MaxDistance, true, CapeLod0Side,
                  CapeMaxDistance);
        CapePaint(lod0, scene.allocator, ClothWeightTarget::TetherStiffness, false, 0, 1.0f);
        ClothingLod lod1(scene.allocator);
        if (degenerate) {
            CapeDegenerate(lod1.simMesh);
            CapePaint(lod1, scene.allocator, ClothWeightTarget::MaxDistance, true, 1,
                      CapeMaxDistance);
        } else {
            CapeGrid(lod1.simMesh, CapeLod1Side, CapeLod1Spacing);
            CapePaint(lod1, scene.allocator, ClothWeightTarget::MaxDistance, true, CapeLod1Side,
                      CapeMaxDistance);
        }

        if (!cloth.lods.TryPushBack(Move(lod0)) || !cloth.lods.TryPushBack(Move(lod1)) ||
            !cloth.usedBoneNames.TryPushBack(value.bones.bones[1].name) ||
            !cloth.usedBoneNames.TryPushBack(missing)) {
            return false;
        }

        const usize lodCount = value.sourceLods.Size();
        for (usize lod = 0; lod < lodCount; ++lod) {
            const int32 clothLod = CapeLodMapValue(lod, lodCount);
            if (!cloth.lodMap.TryPushBack(clothLod)) {
                return false;
            }

            if (clothLod == ClothNoLod) {
                continue;
            }

            SkeletalMeshClothBinding binding;
            binding.section = 0;
            binding.dataIndex = static_cast<uint32>(added.Value());
            binding.clothLod = static_cast<uint32>(clothLod);
            if (!value.sourceLods[lod].clothBindings.TryPushBack(binding)) {
                return false;
            }
        }

        return true;
    });
}

// 에디터 천이 쿠킹 전 값 그대로인지다(쿠킹이 바꾸는 칸 — 8.9절 6, lodMap은 AddCape가 넣은 원본 LOD
// 번호 값).
inline bool CapeUntouched(CookScene& scene) noexcept {
    return scene.Edit([](SkeletalMesh& value) noexcept {
        if (value.clothing.Size() != 1) {
            return false;
        }

        const ClothingData& cloth = value.clothing[0];
        const usize lodCount = value.sourceLods.Size();
        bool same = cloth.usedBoneIndices.IsEmpty() && cloth.referenceBoneIndex == 0 &&
                    cloth.lodMap.Size() == lodCount;
        for (usize lod = 0; same && lod < lodCount; ++lod) {
            same = cloth.lodMap[lod] == CapeLodMapValue(lod, lodCount);
        }

        for (const ClothingLod& lod : cloth.lods) {
            const ClothSimMesh& sim = lod.simMesh;
            same = same && sim.weightMaps.IsEmpty() && sim.selfCollisionVertices.IsEmpty() &&
                   sim.euclideanTethers.tethers.IsEmpty() &&
                   sim.geodesicTethers.tethers.IsEmpty() &&
                   sim.geodesicTethers.batchStarts.IsEmpty() && sim.fixedVertexCount == 0 &&
                   lod.transitionUpSkinData.IsEmpty() && lod.transitionDownSkinData.IsEmpty();
        }

        return same && cloth.lods[0].simMesh.boneData[0].influenceCount == CapeSourceInfluences;
    });
}

} // namespace rocks::test::skeletal_mesh_cook_test
