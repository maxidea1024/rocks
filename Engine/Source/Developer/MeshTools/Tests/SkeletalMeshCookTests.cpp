#include "MeshCookNuggetScene.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <MeshTools/Clothing/ClothMeshToMeshMapping.h>
#include <MeshTools/Clothing/ClothTetherCook.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 스킨 메시 쿠킹 처리기 시험이다(Docs/Design/MeshAnimationAssets 6.7.2절): 쿠킹 패키지(EditorOnly
// 없음·ValidateSkeletalMesh·LOD bulk 값 검증 통과·inverse-bind bulk 값·화면 크기·LOD 전환 여유),
// 대상 프로파일 값과 LOD 머티리얼 맵 굽기, 서버 프로파일(stream 없음, 본 목록·inverse-bind 남음),
// LOD 입력(원본 없는 LOD 빼기·축소 활성 원본 빌드·baked), 실패(LOD 없음·LOD 수 초과·본 계층 위반)와
// 에디터 객체 되돌리기, 너겟(미적중 → 적중 → verify → 손상 적중), 너겟 키(본·맵·스킨 설정은 바꾸고
// 화면 크기·전환 여유·minLod는 그대로), 너겟 머리 왕복·손상, 처리기 등록. 천(Docs/Design/
// ClothSimulation 8.11절): 쿠킹 천 값·천 섹션·매핑, 적중·verify·경고 순서, 키, 서버 프로파일,
// 원본 LOD 빼기, 바인딩·map 오류와 쓰기 실패의 되돌리기.
using namespace rocks;
namespace skeletal_mesh_cook_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;

using graphics::VertexFormat;
using rocks::asset_database_test::TempProject;
using namespace rocks::skinned_mesh_test;

namespace {

// 시험 메시의 본 수다(사슬 — 정점은 모두 본 1에 붙는다).
constexpr uint32 TestBones = 2;

AssetId MeshId(uint64 seed) noexcept {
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
bool BuildSkinnedQuad(MeshSource& quad) noexcept {
    return mesh_source_test::BuildQuad(quad) && RigidWeights(quad, 1) != MeshNoAttribute;
}

// 스킨 사각형에 가중치 프로필 Cloth(모든 정점 본 0), 위치 morph Smile(정점 1 z + 5), 법선만 있는
// morph Blink(코너 2 법선 변화)를 더한다.
bool BuildRiggedQuad(MeshSource& quad) noexcept {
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
const SkeletalMesh* CookAndLoad(CookScene& scene, const SkeletalMeshCookProcessor& processor,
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

usize CountWarnings(const CookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == code && warning.warning ? 1 : 0;
    }

    return count;
}

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 천 시험 격자다(LOD 0은 3 × 3 간격 50cm — 렌더 사각형 100 × 100을 덮는다, LOD 1은 2 × 2 간격
// 100cm). 움직이는 정점의 MaxDistance는 CapeMaxDistance, 행 0은 0(고정)이다.
constexpr uint32 CapeLod0Side = 3;
constexpr float CapeLod0Spacing = 50.0f;
constexpr uint32 CapeLod1Side = 2;
constexpr float CapeLod1Spacing = 100.0f;
constexpr float CapeMaxDistance = 10.0f;
// 원본 bone 영향 칸 수다(정점 0만 칸 둘 — 가중 1, 0 — 이라 쿠킹 정규화가 하나로 줄인다).
constexpr uint32 CapeSourceInfluences = 2;

// side × side 격자(xy 평면, 법선 +z)를 채운다. 정점마다 쓰는 본 0번이다.
void CapeGrid(ClothSimMesh& mesh, uint32 side, float spacing) noexcept {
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
void CapeDegenerate(ClothSimMesh& mesh) noexcept {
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
void CapePaint(ClothingLod& lod, Allocator& allocator, ClothWeightTarget target, bool enabled,
               usize fixed, float value) noexcept {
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
int32 CapeLodMapValue(usize lod, usize lodCount) noexcept {
    if (lod == 0) {
        return 0;
    }

    return lod + 1 == lodCount ? 1 : ClothNoLod;
}

// 천 Cape 하나를 더하고 lodMap 값이 ClothNoLod가 아닌 원본 LOD마다 섹션 0을 바인딩한다(lodMap은
// CapeLodMapValue). LOD 0은 영향 다섯, 켠 MaxDistance map과 꺼진 TetherStiffness map이고, 자기
// 충돌 구를 켠다. 쓰는 본은 본 1과 없는 이름(Warning ClothBoneMissing)이다. degenerate면 LOD 1이
// 퇴화 삼각형 하나다.
bool AddCape(CookScene& scene, bool degenerate = false) noexcept {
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
bool CapeUntouched(CookScene& scene) noexcept {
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

bool SameMappings(Span<const ClothRenderMapping> a, Span<const ClothRenderMapping> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        uint8 left[ClothRenderMappingBytes] = {};
        uint8 right[ClothRenderMappingBytes] = {};
        WriteClothRenderMapping(a[index], left);
        WriteClothRenderMapping(b[index], right);
        if (!platform::MemoryEquals(left, right, ClothRenderMappingBytes)) {
            return false;
        }
    }

    return true;
}

bool SameTethers(const ClothTethers& a, const ClothTethers& b) noexcept {
    if (a.tethers.Size() != b.tethers.Size() || a.batchStarts.Size() != b.batchStarts.Size()) {
        return false;
    }

    for (usize index = 0; index < a.tethers.Size(); ++index) {
        const ClothTether& left = a.tethers[index];
        const ClothTether& right = b.tethers[index];
        if (left.kinematicIndex != right.kinematicIndex ||
            left.dynamicIndex != right.dynamicIndex ||
            platform::BitCast<uint32>(left.referenceLength) !=
                platform::BitCast<uint32>(right.referenceLength)) {
            return false;
        }
    }

    for (usize index = 0; index < a.batchStarts.Size(); ++index) {
        if (a.batchStarts[index] != b.batchStarts[index]) {
            return false;
        }
    }

    return true;
}

// 쿠킹 천의 비싼 값이 같은 입력의 CX2a 함수 결과와 같은지다(tether·전환 — 값 자체는 CX2a 시험이
// 손 계산으로 본다).
bool CapeExpensiveMatches(const ClothingData& cloth, Allocator& allocator) noexcept {
    for (usize index = 0; index < cloth.lods.Size(); ++index) {
        const ClothingLod& lod = cloth.lods[index];
        const ClothSimMesh& sim = lod.simMesh;
        ClothTethers euclidean(allocator);
        ClothTethers geodesic(allocator);
        if (!BuildClothTethers(sim.positions.View(), sim.indices.View(), sim.weightMaps.View(),
                               cloth.config, allocator, euclidean, geodesic) ||
            !SameTethers(euclidean, sim.euclideanTethers) ||
            !SameTethers(geodesic, sim.geodesicTethers)) {
            return false;
        }

        const ClothSimMesh* sources[2] = {
            index > 0 ? &cloth.lods[index - 1].simMesh : nullptr,
            index + 1 < cloth.lods.Size() ? &cloth.lods[index + 1].simMesh : nullptr};
        const Array<ClothRenderMapping>* stored[2] = {&lod.transitionUpSkinData,
                                                      &lod.transitionDownSkinData};
        for (usize side = 0; side < 2; ++side) {
            Array<ClothRenderMapping> expected(allocator);
            if (sources[side] != nullptr) {
                ClothMappingInput input;
                input.targetPositions = sim.positions.View();
                input.targetNormals = sim.normals.View();
                input.targetIndices = sim.indices.View();
                input.sourcePositions = sources[side]->positions.View();
                input.sourceIndices = sources[side]->indices.View();
                if (!GenerateClothMeshToMeshMappings(input, allocator, expected)) {
                    return false;
                }
            }

            if (!SameMappings(expected.View(), stored[side]->View())) {
                return false;
            }
        }
    }

    return true;
}

// 너겟 값들의 사본이다(손상 시험).
bool CopyNuggetValues(Span<const NuggetValue> values, Allocator& allocator,
                      Array<NuggetValue>& out) noexcept {
    for (const NuggetValue& source : values) {
        NuggetValue value(allocator);
        value.id = source.id;
        if (!value.bytes.TryAppend(source.bytes.View()) || !out.TryPushBack(Move(value))) {
            return false;
        }
    }

    return true;
}

// 쓰기마다 실패하는 sink다(되돌리기 시험).
class FailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override {
        (void)offset;
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

// 경고 목록의 끝 count개가 codes(모두 detail 0)인지다.
bool EndsWithWarnings(const CookOut& out, Span<const AssetDiagnosticCode> codes) noexcept {
    if (out.warnings.Size() < codes.Size()) {
        return false;
    }

    const usize first = out.warnings.Size() - codes.Size();
    for (usize index = 0; index < codes.Size(); ++index) {
        const CookDiagnostic& warning = out.warnings[first + index];
        if (warning.code != codes[index] || !warning.warning || warning.setting != 0) {
            return false;
        }
    }

    return true;
}

bool SameWarnings(const CookOut& a, const CookOut& b) noexcept {
    if (a.warnings.Size() != b.warnings.Size()) {
        return false;
    }

    for (usize index = 0; index < a.warnings.Size(); ++index) {
        if (a.warnings[index].code != b.warnings[index].code ||
            a.warnings[index].setting != b.warnings[index].setting) {
            return false;
        }
    }

    return true;
}

} // namespace

// 쿠킹 패키지: LOD 하나(영향 4칸 UByte4·UByte4Unorm, bone map = 본 1, 필요 본 전체),
// EditorOnly(원본 LOD) 없음, 화면 크기 = LOD 정보 기본 1.0(자동 계산 없음), LOD 전환 여유 그대로,
// inverse-bind bulk가 본마다 기준 pose 역행렬(float — 본 0은 PoseFor(0)의 역), 에디터 객체 되돌림.
TEST(SkeletalMeshCook_CookedPackage) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].lodHysteresis = 0.25f;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(processor.Builds() == 1 && out.warnings.IsEmpty());
    CHECK(mesh->sourceLods.IsEmpty() && mesh->bones.bones.Size() == TestBones);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    const SkinnedRenderLod& lod = mesh->renderData.lods[0];
    CHECK(lod.screenSize == SkeletalMeshSourceLod::DefaultScreenSize &&
          lod.lodHysteresis == 0.25f && lod.vertexCount == 4 && lod.sections.Size() == 1);
    CHECK(lod.influencesPerVertex == MeshCookedInfluencesLow &&
          lod.boneIndices.vertexFormat == graphics::VertexFormatNumber(VertexFormat::UByte4) &&
          lod.boneWeights.vertexFormat == graphics::VertexFormatNumber(VertexFormat::UByte4Unorm));
    CHECK(lod.boneMap.Size() == 1 && lod.boneMap[0] == 1 && lod.requiredBones.Size() == TestBones);
    CHECK(mesh->renderData.box.max.x == 100.0);
    // inverse-bind: 본 0의 행렬 × 기준 pose 행렬 = 단위(float 오차 안).
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(package != nullptr);
    auto binds = package->BulkBytes(mesh->renderData.inverseBindMatrices);
    REQUIRE(binds);
    Mat4d inverse;
    for (usize at = 0; at < 16; ++at) {
        inverse.m[at] = platform::BitCast<float>(
            LoadLittleEndian<uint32>(binds.Value().Data() + at * sizeof(float)));
    }

    const Mat4d product = inverse * animation_test::PoseFor(0).ToMatrix();
    CHECK(product.Equals(Mat4d{}, 1.0e-4));
    CHECK(scene.EditorUntouched());
}

// 대상 프로파일 값과 LOD 머티리얼 맵: 화면 크기·minLod는 프로파일 값(minLod는 쿠킹 LOD 번호),
// LOD 1의 맵 {1}은 그 섹션 materialIndex로 굽고 LOD 0은 그대로다.
TEST(SkeletalMeshCook_ProfileValuesAndMaterialMap) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(2, 2, 2));
    const Name windows = scene.names.TryIntern("Windows").Value();
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[1].screenSize.defaultValue = 0.5f;
        return value.sourceLods[1].screenSize.perPlatform.Insert(windows, 0.3f).IsOk() &&
               value.minLod.perPlatform.Insert(windows, 1).IsOk() &&
               value.sourceLods[1].lodMaterialMap.TryPushBack(1).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 2);
    CHECK(mesh->renderData.lods[0].screenSize == 1.0f &&
          mesh->renderData.lods[1].screenSize == 0.3f);
    CHECK(mesh->renderData.lods[0].sections[0].materialIndex == 0 &&
          mesh->renderData.lods[1].sections[0].materialIndex == 1);
    CHECK(mesh->minLod.defaultValue == 1 && mesh->minLod.perPlatform.IsEmpty());
    CHECK(scene.EditorUntouched());
}

// 서버 프로파일(backend 없음): stream·data·영향 없음, 섹션·정점 수·bounds·bone map·필요 본·
// inverse-bind 남음.
TEST(SkeletalMeshCook_ServerProfile) {
    CookScene scene("");
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(3));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    const SkinnedRenderLod& lod = mesh->renderData.lods[0];
    CHECK(lod.data.IsEmpty() && lod.positions.byteSize == 0 && lod.indices.byteSize == 0 &&
          lod.boneIndices.byteSize == 0 && lod.influencesPerVertex == 0 &&
          lod.texCoords.IsEmpty() && lod.vertexCount == 4 && lod.sections.Size() == 1);
    CHECK(lod.boneMap.Size() == 1 && lod.requiredBones.Size() == TestBones);
    CHECK(!mesh->renderData.inverseBindMatrices.IsEmpty() && mesh->renderData.box.max.y == 100.0);
}

// LOD 입력: 원본 없는 LOD는 빠지고(경고, minLod 옮김), 축소 활성 원본은 축소 없이 빌드(경고), 생성
// LOD의 baked 원본은 그것으로 빌드(경고 없음).
TEST(SkeletalMeshCook_LodInputs) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(4, 3));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        value.sourceLods[2].reduction.percentTriangles = 0.5f;
        value.minLod.defaultValue = 2;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods.Size() == 2 && processor.Builds() == 2);
    CHECK(CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 2);
    CHECK(mesh->minLod.defaultValue == 1);
    CHECK(scene.EditorUntouched(2));

    // 프로파일이 덮어쓴 minLod도 쿠킹 LOD 번호로 옮기고, 에디터의 표는 되돌린다.
    const Name windows = scene.names.TryIntern("Windows").Value();
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        value.minLod.defaultValue = 0;
        return value.minLod.perPlatform.Insert(windows, 2).IsOk();
    }));
    CookOut overriddenOut(scene.allocator);
    Loaded overriddenLoaded;
    const SkeletalMesh* overridden = CookAndLoad(scene, processor, overriddenOut, overriddenLoaded);
    REQUIRE(overridden != nullptr);
    CHECK(overridden->renderData.lods.Size() == 2 && overridden->minLod.defaultValue == 1);
    CHECK(scene.EditorUntouched(0));
    CHECK(scene.Edit(
        [&](SkeletalMesh& value) noexcept { return value.minLod.Resolve(windows) == 2; }));

    CookScene baked;
    REQUIRE(baked.ready);
    REQUIRE(baked.Make(5, 1));
    REQUIRE(baked.Edit([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& lod = value.sourceLods[0];
        lod.hasSource = false;
        lod.hasBakedSource = true;
        MeshSource quad(baked.allocator);
        return BuildSkinnedQuad(quad) &&
               quad.Store(baked.sourceBulk, baked.names, lod.bakedSource).IsOk();
    }));
    CookOut bakedOut(baked.allocator);
    Loaded bakedLoaded;
    const SkeletalMesh* bakedMesh = CookAndLoad(baked, processor, bakedOut, bakedLoaded);
    REQUIRE(bakedMesh != nullptr);
    CHECK(bakedMesh->renderData.lods.Size() == 1 && bakedOut.warnings.IsEmpty());
}

// 실패: 쓸 LOD 없음 InvalidSource, 원본 LOD 9개 InvalidSetting, 본 계층 위반(부모가 자기보다 뒤)
// InvalidSkeletonData(detail = 본). 에디터 객체는 그대로다.
TEST(SkeletalMeshCook_Failures) {
    CookScene scene;
    REQUIRE(scene.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(6, 1));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        return true;
    }));
    CookOut none(scene.allocator);
    CHECK(!scene.Cook(processor, none) && none.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(scene.EditorUntouched());
    REQUIRE(scene.Make(7, SkeletalMeshMaxLods + 1));
    CookOut many(scene.allocator);
    CHECK(!scene.Cook(processor, many) && many.failure.code == AssetDiagnosticCode::InvalidSetting);
    CHECK(scene.EditorUntouched());
    REQUIRE(scene.Make(8, 1));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.bones.bones[0].parentIndex = 1;
        return true;
    }));
    CookOut bones(scene.allocator);
    CHECK(!scene.Cook(processor, bones) &&
          bones.failure.code == AssetDiagnosticCode::InvalidSkeletonData);
    CHECK(processor.Builds() == 0 && scene.EditorUntouched());
}

// 빈 메시(원본 LOD 0개 — 6.7.2절): 본은 남고 쿠킹 LOD·inverse-bind 없이 성공하며 EmptyMesh 경고
// 하나다. 미적중·적중·verify가 같은 byte·같은 경고다(서버 프로파일도).
TEST(SkeletalMeshCook_EmptyMesh) {
    for (const StringView backend : {StringView("D3D12"), StringView("")}) {
        CookScene scene(backend);
        REQUIRE(scene.ready);
        SkeletalMeshCookProcessor processor;
        REQUIRE(scene.Make(10, 0));
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr);
        CHECK(processor.Builds() == 0 && mesh->renderData.lods.IsEmpty());
        CHECK(!mesh->bones.bones.IsEmpty() && mesh->renderData.inverseBindMatrices.IsEmpty());
        CHECK(mesh->renderData.sphereRadius == 0.0);
        CHECK(out.warnings.Size() == 1 && CountWarnings(out, AssetDiagnosticCode::EmptyMesh) == 1);
        CHECK(scene.EditorUntouched());

        NuggetScene nuggets(scene.allocator, backend.IsEmpty() ? "skeletal-mesh-cook-empty-server"
                                                               : "skeletal-mesh-cook-empty");
        REQUIRE(nuggets.ready);
        CookOut miss(scene.allocator);
        REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
        for (const bool verify : {false, true}) {
            CookOut hit(scene.allocator);
            REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get(), verify));
            CHECK(SameBytes(hit.sink.Bytes(), miss.sink.Bytes()));
            CHECK(hit.warnings.Size() == 1 &&
                  CountWarnings(hit, AssetDiagnosticCode::EmptyMesh) == 1);
        }
    }
}

// LOD가 없는 메시에 천 데이터만 있어도 쿠킹·로드된다(lodMap도 비어 있다). 에디터 천은 그대로다.
TEST(SkeletalMeshCook_EmptyMeshWithCloth) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(11, 0) && AddCape(scene));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(processor.Builds() == 0 && mesh->renderData.lods.IsEmpty());
    REQUIRE(mesh->clothing.Size() == 1);
    CHECK(mesh->clothing[0].lodMap.IsEmpty() && mesh->clothing[0].lods.Size() == 2);
    CHECK(CountWarnings(out, AssetDiagnosticCode::EmptyMesh) == 1);
    CHECK(CapeUntouched(scene));
}

// 너겟: 미적중 → Put → 적중(빌드 없음, 같은 패키지 byte) → verify(다시 빌드, 일치) → 손상 적중(값
// 머리만)은 미적중으로 다시 빌드한다. 서버 프로파일도 적중한다(머리·inverse-bind 둘).
TEST(SkeletalMeshCook_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-nuggets");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(9, 2));
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    const ContentHash key = processor.LastNuggetKey();
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));
    CHECK(processor.Builds() == 4);
    CHECK(scene.EditorUntouched());

    Array<NuggetValue> broken(scene.allocator);
    NuggetValue head(scene.allocator);
    head.id = NuggetSccValueId(0, 0);
    REQUIRE(head.bytes.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>("bad"), 3)));
    REQUIRE(broken.TryPushBack(Move(head)));
    REQUIRE(nuggets.Replace(key, scene.asset, broken));
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.Builds() == 6);
    CHECK(SameBytes(rebuilt.sink.Bytes(), first.sink.Bytes()));

    scene.profile.graphicsBackends.Clear();
    CookOut serverMiss(scene.allocator);
    REQUIRE(scene.Cook(processor, serverMiss, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != key && processor.Builds() == 8);
    CookOut serverHit(scene.allocator);
    REQUIRE(scene.Cook(processor, serverHit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 8 && SameBytes(serverMiss.sink.Bytes(), serverHit.sink.Bytes()));
}

// 프로필·morph: 이름은 원본 속성 이름에서 접두를 뗀 것(Cloth, Smile, 법선만 있는 Blink)이고 적중
// 왕복(같은 패키지 byte)·verify가 이름을 지킨다. 서버 프로파일은 이름만 남긴다(stream 비움,
// deltaCount 0).
TEST(SkeletalMeshCook_ProfilesAndMorphs) {
    for (const StringView backend : {StringView("D3D12"), StringView("")}) {
        CookScene scene(backend);
        REQUIRE(scene.ready);
        NuggetScene nuggets(scene.allocator, backend.IsEmpty() ? "skeletal-mesh-cook-rig-server"
                                                               : "skeletal-mesh-cook-rig");
        REQUIRE(nuggets.ready);
        REQUIRE(scene.Make(11, 1));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            MeshSource quad(scene.allocator);
            return BuildRiggedQuad(quad) &&
                   quad.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
        }));
        SkeletalMeshCookProcessor processor;
        CookOut miss(scene.allocator);
        REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
        CookOut hit(scene.allocator);
        REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
        CHECK(processor.Builds() == 1 && SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
        CookOut verify(scene.allocator);
        REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));
        CHECK(processor.Builds() == 2);
        Loaded loaded;
        REQUIRE(scene.Load(hit.sink.Bytes(), loaded));
        const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 1);
        const SkinnedRenderLod& lod = mesh->renderData.lods[0];
        REQUIRE(lod.skinWeightProfiles.Size() == 1 && lod.morphTargets.Size() == 2);
        CHECK(lod.skinWeightProfiles[0].name == scene.names.TryFind("Cloth").Value() &&
              lod.morphTargets[0].name == scene.names.TryFind("Smile").Value() &&
              lod.morphTargets[1].name == scene.names.TryFind("Blink").Value());
        if (backend.IsEmpty()) {
            CHECK(lod.skinWeightProfiles[0].boneIndices.byteSize == 0 &&
                  lod.skinWeightProfiles[0].boneWeights.byteSize == 0 &&
                  lod.morphTargets[0].deltaCount == 0 && lod.morphTargets[1].deltas.byteSize == 0);
        } else {
            CHECK(lod.skinWeightProfiles[0].boneWeights.byteSize == lod.boneWeights.byteSize &&
                  lod.morphTargets[0].deltaCount != 0 && lod.morphTargets[1].deltaCount != 0);
        }

        CHECK(ValidateSkeletalMesh(*mesh, scene.allocator));
    }
}

// 적중 거절: part 하나 빠짐, inverse-bind byte 수 틀림, 천 없는 메시의 천 계산 값 byte가 비지 않음,
// LOD bulk의 영향 번호가 bone map 밖이면
// 미적중으로 다시 빌드한다(각 경우 좋은 값에서 시작). 검증을 통과하는 손상(위치 값)은 적중으로 받고
// verify가 NuggetMismatch로 잡는다. 적중의 본 계층 검사는 본을 바꾸면 키가 바뀌어 시험으로 닿지
// 않는다(쿠킹 패키지가 본을 담으므로 적중에서도 보는 방어다).
TEST(SkeletalMeshCook_HitRejections) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-rejects");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(12, 1));
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    const ContentHash key = processor.LastNuggetKey();
    Loaded loaded;
    REQUIRE(scene.Load(first.sink.Bytes(), loaded));
    const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr);
    const uint64 boneIndexAt = mesh->renderData.lods[0].boneIndices.offset;
    NuggetCacheGetResult good = nuggets.cache->GetSccMember(NuggetBucketMesh, key, scene.asset);
    // part: 머리, inverse-bind, 천 계산 값(천 없음 — 0 byte), LOD 0.
    REQUIRE(good.status == NuggetStatus::Hit && good.values.Size() == 4 &&
            good.values[2].bytes.IsEmpty());
    // 좋은 값의 사본에 mutate를 적용해 바꿔 쓴다.
    auto replaceWith = [&](auto&& mutate) noexcept {
        Array<NuggetValue> values(scene.allocator);
        for (const NuggetValue& source : good.values) {
            NuggetValue value(scene.allocator);
            value.id = source.id;
            CHECK(value.bytes.TryAppend(source.bytes.View()));
            CHECK(values.TryPushBack(Move(value)));
        }

        mutate(values);
        return nuggets.Replace(key, scene.asset, values);
    };
    auto rebuilds = [&](auto&& mutate) noexcept {
        if (!replaceWith(mutate)) {
            return false;
        }

        const uint64 before = processor.Builds();
        CookOut out(scene.allocator);
        return scene.Cook(processor, out, nuggets.cache.Get()).IsOk() &&
               processor.Builds() == before + 1 && SameBytes(out.sink.Bytes(), first.sink.Bytes());
    };
    CHECK(rebuilds([](Array<NuggetValue>& values) noexcept { (void)values.TryPopBack(); }));
    CHECK(rebuilds([](Array<NuggetValue>& values) noexcept {
        (void)values[1].bytes.TryResize(values[1].bytes.Size() - 4);
    }));
    CHECK(rebuilds(
        [](Array<NuggetValue>& values) noexcept { (void)values[2].bytes.TryPushBack(0); }));
    CHECK(rebuilds([&](Array<NuggetValue>& values) noexcept {
        values[3].bytes[static_cast<usize>(boneIndexAt)] = 0xFF;
    }));

    // 위치 값 손상: 적중으로 받고(빌드 없음), verify는 NuggetMismatch로 실패한다.
    REQUIRE(replaceWith([](Array<NuggetValue>& values) noexcept {
        StoreLittleEndian<uint32>(values[3].bytes.Data(), platform::BitCast<uint32>(12345.0f));
    }));
    const uint64 before = processor.Builds();
    CookOut trusted(scene.allocator);
    REQUIRE(scene.Cook(processor, trusted, nuggets.cache.Get()));
    CHECK(processor.Builds() == before && !SameBytes(trusted.sink.Bytes(), first.sink.Bytes()));
    CookOut verify(scene.allocator);
    CHECK(!scene.Cook(processor, verify, nuggets.cache.Get(), true) &&
          verify.failure.code == AssetDiagnosticCode::NuggetMismatch);
    CHECK(scene.EditorUntouched());
}

// 너겟 키: 메시 본(pose)·LOD 머티리얼 맵·스킨 설정은 키를 바꾸고, 화면 크기·LOD 전환 여유·minLod·
// bounds 확장·내용 원본의 파일 기록은 바꾸지 않는다(너겟 밖 값). 스켈레톤 참조는 키가 읽지
// 않는다(6.7.2절 3).
TEST(SkeletalMeshCook_NuggetKeys) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-keys");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(10, 1));
    auto keyAfter = [&](auto&& edit) noexcept {
        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        return processor.LastNuggetKey();
    };
    const ContentHash base = keyAfter([](SkeletalMesh&) noexcept { return true; });
    CHECK(keyAfter([](SkeletalMesh& value) noexcept {
              value.sourceLods[0].screenSize.defaultValue = 0.5f;
              value.sourceLods[0].lodHysteresis = 0.1f;
              value.minLod.defaultValue = 1;
              value.positiveBoundsExtension = Vec3d(1.0, 2.0, 3.0);
              value.contentSources.last = SkeletalMeshContent::Geometry;
              return value.contentSources.geometry.path.TryAssign("Art/Body.glb").IsOk();
          }) == base);
    const ContentHash poseKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.bones.referencePose[1].translation.x += 1.0;
        return true;
    });
    CHECK(poseKey != base);
    const ContentHash mapKey = keyAfter([](SkeletalMesh& value) noexcept {
        return value.sourceLods[0].lodMaterialMap.TryPushBack(SkeletalMeshNoMaterialRemap).IsOk();
    });
    CHECK(mapKey != poseKey);
    const ContentHash skinKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].build.useHighPrecisionSkinWeights = true;
        return true;
    });
    CHECK(skinKey != mapKey);
    // 16비트 가중치 빌드는 UShort4Unorm으로 쿠킹된다.
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods[0].boneWeights.vertexFormat ==
          graphics::VertexFormatNumber(VertexFormat::UShort4Unorm));
}

// 섹션 disabled(천 "Remove From Mesh" — MeshEditor 5.6절): 쿠킹 섹션에 옮기고 삼각형·정점 범위는
// 그대로이며 너겟 키가 바뀐다. 항목 없는 섹션은 false이고, LOD 0 항목의 disabled는 항목 없는 LOD 1
// 섹션이 물려받지 않는다(5.6.2절). 너겟 적중(빌드 없음)도 disabled를 되살린다.
TEST(SkeletalMeshCook_SectionDisabled) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-disabled");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(11, 2));
    CookOut before(scene.allocator);
    REQUIRE(scene.Cook(processor, before, nuggets.cache.Get()));
    const ContentHash baseKey = processor.LastNuggetKey();
    Loaded baseLoaded;
    REQUIRE(scene.Load(before.sink.Bytes(), baseLoaded));
    const SkeletalMesh* base = scene.LoadedMesh(baseLoaded);
    REQUIRE(base != nullptr && base->renderData.lods.Size() == 2);
    const MeshRenderSection baseSection = base->renderData.lods[0].sections[0];
    CHECK(!baseSection.disabled);
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.disabled = true;
        return value.sectionInfo.TryPushBack(entry).IsOk();
    }));
    CookOut after(scene.allocator);
    REQUIRE(scene.Cook(processor, after, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != baseKey);
    Loaded loaded;
    REQUIRE(scene.Load(after.sink.Bytes(), loaded));
    const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    const MeshRenderSection& section = mesh->renderData.lods[0].sections[0];
    CHECK(section.disabled && section.firstIndex == baseSection.firstIndex &&
          section.triangleCount == baseSection.triangleCount &&
          section.minVertex == baseSection.minVertex &&
          section.maxVertex == baseSection.maxVertex &&
          mesh->renderData.lods[0].vertexCount == base->renderData.lods[0].vertexCount);
    CHECK(!mesh->renderData.lods[1].sections[0].disabled);

    // 같은 입력을 다시 쿠킹하면 너겟 적중이고(빌드 없음) 머리 왕복으로 disabled가 그대로다.
    const uint32 builds = processor.Builds();
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds);
    Loaded hitLoaded;
    REQUIRE(scene.Load(hit.sink.Bytes(), hitLoaded));
    const SkeletalMesh* cached = scene.LoadedMesh(hitLoaded);
    REQUIRE(cached != nullptr && cached->renderData.lods.Size() == 2);
    CHECK(cached->renderData.lods[0].sections[0].disabled &&
          !cached->renderData.lods[1].sections[0].disabled);
    CHECK(scene.EditorUntouched());
}

// 섹션 접선 다시 구하기(MeshEditor 8.6절): 켜거나 채널을 바꾸면 너겟 키가 바뀌고 쿠킹 섹션에
// 옮긴다(LOD 1은 LOD 0 항목을 물려받는다). 끈 섹션의 채널과 generateUpToLodIndex는 키도 결과도
// 바꾸지 않는다. 너겟 적중도 값을 되살린다.
TEST(SkeletalMeshCook_SectionRecomputeTangent) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-recompute-tangent");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(11, 2));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        return value.sectionInfo.TryPushBack(MeshSectionInfoEntry{}).IsOk();
    }));
    CookOut before(scene.allocator);
    REQUIRE(scene.Cook(processor, before, nuggets.cache.Get()));
    const ContentHash baseKey = processor.LastNuggetKey();

    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sectionInfo[0].info.recomputeTangentsVertexMaskChannel = SkinVertexColorChannel::Red;
        value.sectionInfo[0].info.generateUpToLodIndex = 1;
        return true;
    }));
    CookOut ignored(scene.allocator);
    REQUIRE(scene.Cook(processor, ignored, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() == baseKey);
    Loaded ignoredLoaded;
    REQUIRE(scene.Load(ignored.sink.Bytes(), ignoredLoaded));
    const SkeletalMesh* off = scene.LoadedMesh(ignoredLoaded);
    REQUIRE(off != nullptr && off->renderData.lods.Size() == 2);
    CHECK(!off->renderData.lods[0].sections[0].recomputeTangent &&
          off->renderData.lods[0].sections[0].recomputeTangentsVertexMaskChannel ==
              SkinVertexColorChannel::None);
    // 위 결과는 너겟 적중이다 — 너겟 없이 구워도 끈 섹션의 채널은 None이다.
    CookOut offBuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, offBuilt));
    Loaded offBuiltLoaded;
    REQUIRE(scene.Load(offBuilt.sink.Bytes(), offBuiltLoaded));
    const SkeletalMesh* offMesh = scene.LoadedMesh(offBuiltLoaded);
    REQUIRE(offMesh != nullptr && offMesh->renderData.lods.Size() == 2);
    CHECK(!offMesh->renderData.lods[0].sections[0].recomputeTangent &&
          offMesh->renderData.lods[0].sections[0].recomputeTangentsVertexMaskChannel ==
              SkinVertexColorChannel::None);

    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sectionInfo[0].info.recomputeTangent = true;
        return true;
    }));
    CookOut red(scene.allocator);
    REQUIRE(scene.Cook(processor, red, nuggets.cache.Get()));
    const ContentHash redKey = processor.LastNuggetKey();
    CHECK(redKey != baseKey);

    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sectionInfo[0].info.recomputeTangentsVertexMaskChannel = SkinVertexColorChannel::Blue;
        return true;
    }));
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != redKey && processor.LastNuggetKey() != baseKey);
    const uint32 builds = processor.Builds();
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds);
    const CookOut* outputs[] = {&miss, &hit};
    for (const CookOut* output : outputs) {
        Loaded loaded;
        REQUIRE(scene.Load(output->sink.Bytes(), loaded));
        const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        for (const SkinnedRenderLod& lod : mesh->renderData.lods) {
            CHECK(lod.sections[0].recomputeTangent &&
                  lod.sections[0].recomputeTangentsVertexMaskChannel ==
                      SkinVertexColorChannel::Blue);
        }
    }

    CHECK(scene.EditorUntouched());
}

// 너겟 머리 왕복(프로필·morph 이름 원문·stream, bone map·필요 본, 영향 칸, 천 섹션)과 손상(버전·LOD
// 수·남는 byte·빠진 byte·이름 길이·천 섹션 수).
TEST(SkeletalMeshCook_NuggetHeader) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    SkeletalMeshRenderData data(allocator);
    SkinnedRenderLod lod(allocator);
    lod.vertexCount = 4;
    lod.data.rawBytes = 256;
    lod.positions = MeshRenderStream{3, 0, 48};
    lod.influencesPerVertex = MeshCookedInfluencesHigh;
    lod.boneIndices = MeshRenderStream{6, 112, 32};
    REQUIRE(lod.texCoords.TryPushBack(MeshRenderStream{14, 80, 32}));
    REQUIRE(lod.boneMap.TryPushBack(3) && lod.boneMap.TryPushBack(9));
    REQUIRE(lod.requiredBones.TryPushBack(0));
    SkinWeightProfileRenderLod profile;
    profile.name = names.TryIntern("Cloth").Value();
    profile.boneWeights = MeshRenderStream{7, 160, 16};
    REQUIRE(lod.skinWeightProfiles.TryPushBack(profile));
    SkinnedMorphTarget morph;
    morph.name = names.TryIntern("Smile").Value();
    morph.deltaCount = 2;
    morph.deltas = MeshRenderStream{MeshRenderStreamNone, 176, 40};
    REQUIRE(lod.morphTargets.TryPushBack(morph));
    MeshRenderSection section;
    section.triangleCount = 2;
    section.forceOpaque = true;
    section.recomputeTangent = true;
    section.recomputeTangentsVertexMaskChannel = SkinVertexColorChannel::Green;
    REQUIRE(lod.sections.TryPushBack(section));
    SkinnedClothSection cloth;
    cloth.sectionIndex = 0;
    cloth.dataIndex = 3;
    cloth.clothLod = 1;
    cloth.influenceCount = ClothRenderInfluencesMultiple;
    cloth.mappings = MeshRenderStream{MeshRenderStreamNone, 224, 4 * 5 * ClothRenderMappingBytes};
    REQUIRE(lod.clothSections.TryPushBack(cloth));
    REQUIRE(data.lods.TryPushBack(Move(lod)));
    data.box = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(1.0, 2.0, 3.0));
    data.sphereRadius = 4.0;
    const MeshCookWarning warnings[1] = {{AssetDiagnosticCode::InfluencesTrimmed, 0}};
    Array<uint8> header(allocator);
    REQUIRE(
        WriteSkeletalMeshNuggetHeader(data, Span<const MeshCookWarning>(warnings), names, header));
    // 읽기는 다른 pool에 intern한다(이름 원문으로 옮겨진다).
    NamePool other(allocator);
    REQUIRE(other.Initialize());
    SkeletalMeshRenderData read(allocator);
    Array<MeshCookWarning> readWarnings(allocator);
    REQUIRE(ReadSkeletalMeshNuggetHeader(header.View(), other, read, readWarnings));
    REQUIRE(read.lods.Size() == 1 && readWarnings.Size() == 1);
    CHECK(readWarnings[0].code == AssetDiagnosticCode::InfluencesTrimmed);
    const SkinnedRenderLod& back = read.lods[0];
    CHECK(read.box.min.z == -3.0 && read.sphereRadius == 4.0 && back.vertexCount == 4 &&
          back.data.rawBytes == 256 && back.texCoords.Size() == 1 &&
          back.influencesPerVertex == MeshCookedInfluencesHigh && back.boneIndices.offset == 112 &&
          back.sections[0].forceOpaque && back.sections[0].recomputeTangent &&
          back.sections[0].recomputeTangentsVertexMaskChannel == SkinVertexColorChannel::Green);
    CHECK(back.boneMap.Size() == 2 && back.boneMap[1] == 9 && back.requiredBones.Size() == 1);
    REQUIRE(back.skinWeightProfiles.Size() == 1 && back.morphTargets.Size() == 1);
    CHECK(back.skinWeightProfiles[0].name == other.TryFind("Cloth").Value() &&
          back.skinWeightProfiles[0].boneWeights.offset == 160);
    CHECK(back.morphTargets[0].name == other.TryFind("Smile").Value() &&
          back.morphTargets[0].deltaCount == 2 && back.morphTargets[0].deltas.byteSize == 40);
    REQUIRE(back.clothSections.Size() == 1);
    const SkinnedClothSection& backCloth = back.clothSections[0];
    CHECK(backCloth.sectionIndex == 0 && backCloth.dataIndex == 3 && backCloth.clothLod == 1 &&
          backCloth.influenceCount == ClothRenderInfluencesMultiple &&
          backCloth.mappings.offset == 224 &&
          backCloth.mappings.byteSize == 4 * 5 * ClothRenderMappingBytes);

    auto rejects = [&](auto&& mutate) noexcept {
        Array<uint8> broken(allocator);
        CHECK(broken.TryAppend(header.View()));
        mutate(broken);
        SkeletalMeshRenderData out(allocator);
        Array<MeshCookWarning> outWarnings(allocator);
        return ReadSkeletalMeshNuggetHeader(broken.View(), other, out, outWarnings).Error() ==
               ErrorCode::CorruptData;
    };
    CHECK(rejects([](Array<uint8>& b) noexcept { b[0] = 9; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[4] = 9; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { (void)b.TryPushBack(0); }));
    CHECK(rejects([](Array<uint8>& b) noexcept { (void)b.TryPopBack(); }));
    // 모든 길이로 자르면 실패하고, byte마다 0xFF로 덮어도 성공 또는 CorruptData다(넘겨 읽기
    // 없음).
    for (usize size = 0; size < header.Size(); ++size) {
        SkeletalMeshRenderData out(allocator);
        Array<MeshCookWarning> outWarnings(allocator);
        CHECK(ReadSkeletalMeshNuggetHeader(Span<const uint8>(header.Data(), size), other, out,
                                           outWarnings)
                  .Error() == ErrorCode::CorruptData);
    }

    for (usize at = 0; at < header.Size(); ++at) {
        Array<uint8> broken(allocator);
        REQUIRE(broken.TryAppend(header.View()));
        broken[at] = 0xFF;
        SkeletalMeshRenderData out(allocator);
        Array<MeshCookWarning> outWarnings(allocator);
        const Result<void> read =
            ReadSkeletalMeshNuggetHeader(broken.View(), other, out, outWarnings);
        CHECK(read.IsOk() || read.Error() == ErrorCode::CorruptData);
    }

    // 끝은 천 섹션(수 4 + 항목 36)이다. 천 섹션 수를 크게 하고, morph 이름 byte 수(그 앞에서 이름 5
    // + 수 4 + stream 20 + 앞 4)를 크게 한다.
    constexpr usize ClothTailBytes = 4 + 4 * 4 + 20;
    CHECK(rejects([](Array<uint8>& b) noexcept {
        StoreLittleEndian<uint32>(b.Data() + b.Size() - ClothTailBytes, 2u);
    }));
    CHECK(rejects([](Array<uint8>& b) noexcept {
        StoreLittleEndian<uint32>(b.Data() + b.Size() - ClothTailBytes - 20 - 4 - 5 - 4, 0xffffu);
    }));
    // LOD 수 초과는 쓰기에서 막는다.
    SkeletalMeshRenderData many(allocator);
    for (uint32 index = 0; index <= SkeletalMeshMaxLods; ++index) {
        REQUIRE(many.lods.TryPushBack(SkinnedRenderLod(allocator)));
    }

    CHECK(WriteSkeletalMeshNuggetHeader(many, {}, names, header).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(header.IsEmpty());
}

// 천 하나 든 메시(원본 LOD 둘): 쿠킹 천 값(lodMap = 쿠킹 LOD, 본 번호·없는 이름 0, 기준 본 1, 켠
// map만 밀어 넣음, bone 정규화, 고정 수, 자기 충돌 정점, tether·전환 = CX2a 함수 결과), 천
// 섹션(영향 다섯· 하나)과 매핑 stream, 경고(메시 경고 다음
// ClothBoneMissing·ClothFeatureUnsupported, detail = 천), 에디터 객체 되돌림.
TEST(SkeletalMeshCook_ClothValues) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(20, 2));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.volumeStiffness = 0.5f;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 1 && mesh->renderData.lods.Size() == 2);
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(cloth.lodMap.Size() == 2 && cloth.lodMap[0] == 0 && cloth.lodMap[1] == 1);
    CHECK(cloth.usedBoneIndices.Size() == 2 && cloth.usedBoneIndices[0] == 1 &&
          cloth.usedBoneIndices[1] == 0 && cloth.referenceBoneIndex == 1);
    REQUIRE(cloth.lods.Size() == 2);
    const ClothSimMesh& lod0 = cloth.lods[0].simMesh;
    const ClothSimMesh& lod1 = cloth.lods[1].simMesh;
    REQUIRE(lod0.weightMaps.Size() == 1 && lod1.weightMaps.Size() == 1);
    CHECK(lod0.weightMaps[0].target == ClothWeightTarget::MaxDistance &&
          lod0.weightMaps[0].values.Size() == 9 && lod0.weightMaps[0].values[2] == 0.0f &&
          lod0.weightMaps[0].values[3] == CapeMaxDistance);
    CHECK(lod0.fixedVertexCount == 3 && lod1.fixedVertexCount == 2);
    CHECK(lod0.boneData[0].influenceCount == 1 &&
          lod0.boneData[0].boneIndices[1] == ClothUnusedBoneSlot &&
          lod0.boneData[0].boneWeights[1] == 0.0f);
    const int32 self0[] = {3, 4, 5, 6, 7, 8};
    REQUIRE(lod0.selfCollisionVertices.Size() == 6 && lod1.selfCollisionVertices.Size() == 2);
    CHECK(platform::MemoryEquals(lod0.selfCollisionVertices.Data(), self0, sizeof(self0)));
    CHECK(lod1.selfCollisionVertices[0] == 2 && lod1.selfCollisionVertices[1] == 3);
    CHECK(!lod0.geodesicTethers.tethers.IsEmpty() && lod0.euclideanTethers.tethers.IsEmpty());
    CHECK(cloth.lods[0].transitionUpSkinData.IsEmpty() &&
          cloth.lods[0].transitionDownSkinData.Size() == 9 &&
          cloth.lods[1].transitionUpSkinData.Size() == 4 &&
          cloth.lods[1].transitionDownSkinData.IsEmpty());
    CHECK(CapeExpensiveMatches(cloth, scene.allocator));

    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(package != nullptr);
    for (uint32 index = 0; index < 2; ++index) {
        const SkinnedRenderLod& lod = mesh->renderData.lods[index];
        REQUIRE(lod.clothSections.Size() == 1);
        const SkinnedClothSection& section = lod.clothSections[0];
        const uint32 influences =
            index == 0 ? ClothRenderInfluencesMultiple : ClothRenderInfluencesSingle;
        CHECK(section.sectionIndex == 0 && section.dataIndex == 0 && section.clothLod == index &&
              section.influenceCount == influences);
        REQUIRE(section.mappings.byteSize ==
                uint64{lod.vertexCount} * influences * ClothRenderMappingBytes);
    }

    // 영향 하나(LOD 1): 렌더 정점은 sim 평면 위라 거리 0이고 sim 정점 번호는 4 미만이다.
    const SkinnedRenderLod& single = mesh->renderData.lods[1];
    auto bytes = package->BulkBytes(single.data);
    REQUIRE(bytes);
    for (uint32 vertex = 0; vertex < single.vertexCount; ++vertex) {
        const ClothRenderMapping mapping =
            ReadClothRenderMapping(bytes.Value().Data() + single.clothSections[0].mappings.offset +
                                   usize{vertex} * ClothRenderMappingBytes);
        CHECK(mapping.positionBaryCoordsAndDist.w == 0.0f && mapping.sourceIndices[0] < 4 &&
              mapping.sourceIndices[1] < 4 && mapping.sourceIndices[2] < 4);
    }

    const AssetDiagnosticCode warnings[] = {AssetDiagnosticCode::ClothBoneMissing,
                                            AssetDiagnosticCode::ClothFeatureUnsupported};
    CHECK(EndsWithWarnings(out, Span<const AssetDiagnosticCode>(warnings)));
    CHECK(CountWarnings(out, AssetDiagnosticCode::ClothMappingDegenerate) == 0);
    CHECK(scene.EditorUntouched() && CapeUntouched(scene));
}

// 천 너겟: 미적중(part 다섯 — 천 계산 값 있음) → 적중(빌드 없음, 같은 byte, 경고 셋의 순서·detail이
// 같음 — 퇴화 여부는 part 2에서) → verify → 천 계산 값 손상은 미적중으로 다시 빌드 → 키(sim 위치·
// 법선·map 값·바인딩·LOD 값·kernel 반경·tether 강성·geodesic·자기 충돌 반경은 바꾸고, 감쇠는 키가
// 같고 패키지 byte만 바뀐다).
TEST(SkeletalMeshCook_ClothNuggets) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-cloth");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(21, 2));
    REQUIRE(AddCape(scene, true));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.volumeStiffness = 0.5f;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    const AssetDiagnosticCode warnings[] = {AssetDiagnosticCode::ClothBoneMissing,
                                            AssetDiagnosticCode::ClothFeatureUnsupported,
                                            AssetDiagnosticCode::ClothMappingDegenerate};
    CHECK(EndsWithWarnings(miss, Span<const AssetDiagnosticCode>(warnings)));
    const ContentHash key = processor.LastNuggetKey();
    NuggetCacheGetResult stored = nuggets.cache->GetSccMember(NuggetBucketMesh, key, scene.asset);
    REQUIRE(stored.status == NuggetStatus::Hit && stored.values.Size() == 5);
    CHECK(!stored.values[2].bytes.IsEmpty());

    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 && SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    CHECK(SameWarnings(miss, hit));
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));
    CHECK(processor.Builds() == 4 && SameWarnings(miss, verify));
    CHECK(CapeUntouched(scene));

    // 천 계산 값의 퇴화 byte(끝)를 2로 바꾸면 미적중으로 다시 빌드한다.
    Array<NuggetValue> broken(scene.allocator);
    REQUIRE(CopyNuggetValues(stored.values.View(), scene.allocator, broken));
    broken[2].bytes[broken[2].bytes.Size() - 1] = 2;
    REQUIRE(nuggets.Replace(key, scene.asset, broken));
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.Builds() == 6 && SameBytes(rebuilt.sink.Bytes(), miss.sink.Bytes()));
    CHECK(SameWarnings(miss, rebuilt));

    Array<uint8> lastBytes(scene.allocator);
    auto keyAfter = [&](auto&& edit) noexcept {
        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        lastBytes.Clear();
        CHECK(lastBytes.TryAppend(out.sink.Bytes()));
        return processor.LastNuggetKey();
    };
    const ContentHash positionKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].simMesh.positions[4].z += 1.0f;
        return true;
    });
    CHECK(positionKey != key);
    const ContentHash mapKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].weightMaps[0].values[5] = 9.0f;
        return true;
    });
    CHECK(mapKey != positionKey);
    const ContentHash lodKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].smoothTransition = true;
        return true;
    });
    CHECK(lodKey != mapKey);
    const ContentHash tetherKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.tetherStiffness.low = 0.5f;
        return true;
    });
    CHECK(tetherKey != lodKey);
    const ContentHash normalKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].simMesh.normals[4] = Vec3(0.0f, 0.0f, -1.0f);
        return true;
    });
    CHECK(normalKey != tetherKey);
    const ContentHash kernelKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].skinningKernelRadius = 50.0f;
        return true;
    });
    CHECK(kernelKey != normalKey);
    const ContentHash geodesicKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.useGeodesicDistance = false;
        return true;
    });
    CHECK(geodesicKey != kernelKey);
    const ContentHash sphereKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.selfCollisionSphereRadius = 1.0f;
        return true;
    });
    CHECK(sphereKey != geodesicKey);
    const ContentHash bindingKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].clothBindings.Clear();
        return true;
    });
    CHECK(bindingKey != sphereKey);
    Array<uint8> before(scene.allocator);
    REQUIRE(before.TryAppend(lastBytes.View()));
    const ContentHash dampingKey = keyAfter([](SkeletalMesh& value) noexcept {
        value.clothing[0].config.dampingCoefficient = 0.02f;
        return true;
    });
    CHECK(dampingKey == bindingKey && !SameBytes(before.View(), lastBytes.View()));
}

// 형식이 맞는 다른 천 계산 값(LOD 0 자기 충돌 정점 0번 → 0, 퇴화 byte 0 → 1)에 깨진 머리(part 0)를
// 더하면 천 값 읽기는 성공한 뒤 미적중이다. 다시 빌드는 읽은 비싼 값·퇴화 여부를 모두 덮어 미적중과
// 같은 byte·경고다(ClothSimulation 8.9절 2).
TEST(SkeletalMeshCook_ClothRereadOverwritten) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-cloth-reread");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(30, 2));
    REQUIRE(AddCape(scene));
    SkeletalMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(CountWarnings(miss, AssetDiagnosticCode::ClothMappingDegenerate) == 0);
    const ContentHash key = processor.LastNuggetKey();
    NuggetCacheGetResult stored = nuggets.cache->GetSccMember(NuggetBucketMesh, key, scene.asset);
    REQUIRE(stored.status == NuggetStatus::Hit && stored.values.Size() == 5);
    Array<NuggetValue> changed(scene.allocator);
    REQUIRE(CopyNuggetValues(stored.values.View(), scene.allocator, changed));
    // 천 값 byte: 버전·천 수·천 LOD 수·자기 충돌 정점 수 다음이 첫 정점(int32)이다.
    constexpr usize firstSelfVertex = 16;
    Array<uint8>& cloth = changed[2].bytes;
    REQUIRE(cloth.Size() > firstSelfVertex + 4 && cloth[firstSelfVertex] == 3);
    cloth[firstSelfVertex] = 0;
    REQUIRE(cloth[cloth.Size() - 1] == 0);
    cloth[cloth.Size() - 1] = 1;
    changed[0].bytes[0] ^= 0xFF;
    REQUIRE(nuggets.Replace(key, scene.asset, changed));
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.Builds() == 4 && SameBytes(rebuilt.sink.Bytes(), miss.sink.Bytes()));
    CHECK(SameWarnings(miss, rebuilt) &&
          CountWarnings(rebuilt, AssetDiagnosticCode::ClothMappingDegenerate) == 0);
    CHECK(CapeUntouched(scene));
}

// 적중이어도 키 밖 값(본 이름)은 다시 계산한다: 없는 본 이름을 본 0 이름으로 바꾸면 키가 같아
// 적중(빌드 없음)이고, Warning ClothBoneMissing이 사라지며 패키지의 쓰는 본 이름이 바뀐다.
TEST(SkeletalMeshCook_ClothHitRecomputes) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-cloth-recompute");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(31, 2));
    REQUIRE(AddCape(scene));
    SkeletalMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 &&
          CountWarnings(miss, AssetDiagnosticCode::ClothBoneMissing) == 1);
    const ContentHash key = processor.LastNuggetKey();
    Name rootName;
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        rootName = value.bones.bones[0].name;
        value.clothing[0].usedBoneNames[1] = rootName;
        return true;
    }));
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 && processor.LastNuggetKey() == key);
    CHECK(CountWarnings(hit, AssetDiagnosticCode::ClothBoneMissing) == 0 &&
          !SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    Loaded loaded;
    REQUIRE(scene.Load(hit.sink.Bytes(), loaded));
    const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 1);
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(cloth.usedBoneNames.Size() == 2 && cloth.usedBoneNames[1] == rootName &&
          cloth.usedBoneIndices.Size() == 2 && cloth.usedBoneIndices[0] == 1 &&
          cloth.usedBoneIndices[1] == 0);
}

// 서버 프로파일: 천 섹션 값은 남고 매핑 stream은 비며, 쿠킹 천 값(tether 등)은 있다. 적중도 같다.
TEST(SkeletalMeshCook_ClothServerProfile) {
    CookScene scene("");
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-cloth-server");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(22, 2));
    REQUIRE(AddCape(scene));
    SkeletalMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2 && mesh->clothing.Size() == 1);
    for (const SkinnedRenderLod& lod : mesh->renderData.lods) {
        REQUIRE(lod.clothSections.Size() == 1);
        CHECK(lod.clothSections[0].mappings.byteSize == 0 && lod.data.IsEmpty());
    }

    CHECK(mesh->renderData.lods[0].clothSections[0].influenceCount ==
          ClothRenderInfluencesMultiple);
    CHECK(!mesh->clothing[0].lods[0].simMesh.geodesicTethers.tethers.IsEmpty() &&
          mesh->clothing[0].lods[0].transitionDownSkinData.Size() == 9);
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 4 && SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
}

// 원본 LOD 빼기: 원본 LOD 셋(lodMap 0, −1, 1)에서 LOD 1을 빼면 쿠킹 lodMap은 0, 1이고 쿠킹 LOD 1의
// 천 섹션은 원본 LOD 2의 바인딩(천 LOD 1)이다.
TEST(SkeletalMeshCook_ClothLodDrop) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(23, 3));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        return value.clothing[0].lodMap[1] == ClothNoLod && value.clothing[0].lodMap[2] == 1;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2 && mesh->clothing.Size() == 1);
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(cloth.lodMap.Size() == 2 && cloth.lodMap[0] == 0 && cloth.lodMap[1] == 1);
    REQUIRE(mesh->renderData.lods[1].clothSections.Size() == 1);
    CHECK(mesh->renderData.lods[1].clothSections[0].clothLod == 1 &&
          mesh->renderData.lods[1].clothSections[0].influenceCount == ClothRenderInfluencesSingle);
    CHECK(CapeUntouched(scene));
}

// 천 실패: 섹션 범위 밖·삼각형 0 섹션 바인딩 InvalidSetting(detail = 쿠킹 LOD), 켠 map 값 수 오류
// InvalidSetting(detail = 천), 영향 다섯 퇴화 InvalidSetting(detail = 천), bone 영향 수·원본 lodMap
// 길이·범위·중복(뺀 LOD 포함)·천 단위 검사 InvalidSource(detail = 천), 원본 바인딩 위반
// InvalidSource(detail = 원본 LOD), 이름·공유 설정 InvalidSource(detail = 천), 쓰기 실패(LOD 빼기
// 장면, 미적중·적중) — 모두 에디터 객체(천 칸 포함)가 그대로다.
TEST(SkeletalMeshCook_ClothFailures) {
    CookScene scene;
    REQUIRE(scene.ready);
    SkeletalMeshCookProcessor processor;
    REQUIRE(scene.Make(24, 2));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].clothBindings[0].section = 3;
        return true;
    }));
    CookOut range(scene.allocator);
    CHECK(!scene.Cook(processor, range) &&
          range.failure.code == AssetDiagnosticCode::InvalidSetting && range.failure.detail == 1);
    CHECK(scene.EditorUntouched() && CapeUntouched(scene));

    // 빈 polygon group 하나를 더한 원본이면 섹션 1은 삼각형 0이다.
    REQUIRE(scene.Make(25, 2));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        MeshSource quad(scene.allocator);
        value.sourceLods[1].clothBindings[0].section = 1;
        return BuildSkinnedQuad(quad) && quad.AddPolygonGroup().IsOk() &&
               quad.Store(scene.sourceBulk, scene.names, value.sourceLods[1].source).IsOk();
    }));
    CookOut empty(scene.allocator);
    CHECK(!scene.Cook(processor, empty) &&
          empty.failure.code == AssetDiagnosticCode::InvalidSetting && empty.failure.detail == 1);
    CHECK(scene.EditorUntouched() && CapeUntouched(scene));

    REQUIRE(scene.Make(26, 2));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        return value.clothing[0].lods[1].weightMaps[0].values.TryPushBack(1.0f).IsOk();
    }));
    CookOut count(scene.allocator);
    CHECK(!scene.Cook(processor, count) &&
          count.failure.code == AssetDiagnosticCode::InvalidSetting && count.failure.detail == 0);
    CHECK(scene.EditorUntouched() && CapeUntouched(scene));

    // 실패 하나를 만들고 진단을 본다. 에디터 객체가 그대로인지도 본다(모두 객체 천 칸을 맞바꾸기
    // 전에 실패한다).
    auto expectFailure = [&](uint64 id, auto&& edit, AssetDiagnosticCode code, uint64 detail,
                             bool second = false) noexcept {
        CHECK(scene.Make(id, 2) && AddCape(scene, true));
        if (second) {
            // 둘째 천은 바인딩 없이 둔다(원본 LOD마다 섹션 0은 첫 천).
            CHECK(AddCape(scene) && scene.Edit([](SkeletalMesh& value) noexcept {
                for (SkeletalMeshSourceLod& lod : value.sourceLods) {
                    if (!lod.clothBindings.TryPopBack()) {
                        return false;
                    }
                }

                return true;
            }));
        }

        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(!scene.Cook(processor, out) && out.failure.code == code &&
              out.failure.detail == detail);
        CHECK(scene.EditorUntouched());
    };
    expectFailure(
        40,
        [](SkeletalMesh& value) noexcept {
            value.clothing[0].lods[1].useMultipleInfluences = true;
            return true;
        },
        AssetDiagnosticCode::InvalidSetting, 0);
    expectFailure(
        41,
        [](SkeletalMesh& value) noexcept {
            value.clothing[0].lods[0].simMesh.boneData[1].influenceCount = 13;
            return true;
        },
        AssetDiagnosticCode::InvalidSource, 0);
    expectFailure(
        42,
        [](SkeletalMesh& value) noexcept {
            value.sourceLods[1].clothBindings.Clear();
            return value.clothing[0].lodMap.TryPopBack().IsOk();
        },
        AssetDiagnosticCode::InvalidSource, 0);
    expectFailure(
        43,
        [](SkeletalMesh& value) noexcept { return value.clothing[0].lodMap.TryPopBack().IsOk(); },
        AssetDiagnosticCode::InvalidSource, 1);
    expectFailure(
        44,
        [](SkeletalMesh& value) noexcept {
            value.sourceLods[1].clothBindings[0].clothLod = 0;
            return true;
        },
        AssetDiagnosticCode::InvalidSource, 1);
    expectFailure(
        45,
        [](SkeletalMesh& value) noexcept {
            value.clothing[0].name = Name{};
            return true;
        },
        AssetDiagnosticCode::InvalidSource, 0);
    expectFailure(
        46, [](SkeletalMesh& value) noexcept { return value.clothing.Size() == 2; },
        AssetDiagnosticCode::InvalidSource, 1, true);
    const Name otherName = scene.names.TryIntern("Skirt").Value();
    expectFailure(
        47,
        [&](SkeletalMesh& value) noexcept {
            value.clothing[1].name = otherName;
            value.clothing[1].sharedConfig.iterationCount = 2;
            return true;
        },
        AssetDiagnosticCode::InvalidSource, 1, true);
    // 바인딩 없는 원본 LOD의 lodMap 값이 다른 LOD와 겹친다: 바인딩 검사는 지나고 Prepare 끝의 천
    // 단위 검사가 원본 위반으로 낸다(detail = 천).
    expectFailure(
        48,
        [](SkeletalMesh& value) noexcept {
            value.sourceLods[1].clothBindings.Clear();
            value.clothing[0].lodMap[1] = value.clothing[0].lodMap[0];
            return true;
        },
        AssetDiagnosticCode::InvalidSource, 0);
    // 원본 lodMap이 원본 LOD 수보다 길다(남는 값을 조용히 버리지 않는다).
    expectFailure(
        49,
        [](SkeletalMesh& value) noexcept {
            return value.clothing[0].lodMap.TryPushBack(ClothNoLod).IsOk();
        },
        AssetDiagnosticCode::InvalidSource, 0);

    // 뺀 원본 LOD에만 있는 lodMap 중복: 쿠킹 lodMap(0, 1)에서는 사라지지만 원본 검사가 LOD를 빼기
    // 전에 낸다(detail = 천).
    REQUIRE(scene.Make(50, 3));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        value.clothing[0].lodMap[1] = 0;
        return true;
    }));
    CookOut dropped(scene.allocator);
    CHECK(!scene.Cook(processor, dropped) &&
          dropped.failure.code == AssetDiagnosticCode::InvalidSource &&
          dropped.failure.detail == 0);
    CHECK(scene.EditorUntouched());

    // 원본 LOD 셋에서 LOD 1을 빼면 쿠킹 lodMap(0, 1)과 원본(0, −1, 1)이 다르다 — 쓰기 실패 뒤 원본
    // 값으로 돌아와야 한다(미적중·적중 둘 다).
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-cloth-write");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(27, 3));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        return true;
    }));
    FailingSink failing;
    scene.sinkOverride = &failing;
    CookOut write(scene.allocator);
    CHECK(!scene.Cook(processor, write));
    scene.sinkOverride = nullptr;
    CHECK(scene.EditorUntouched() && CapeUntouched(scene));
    CookOut stored(scene.allocator);
    REQUIRE(scene.Cook(processor, stored, nuggets.cache.Get()));
    const uint64 builds = processor.Builds();
    scene.sinkOverride = &failing;
    CookOut hitWrite(scene.allocator);
    CHECK(!scene.Cook(processor, hitWrite, nuggets.cache.Get()));
    scene.sinkOverride = nullptr;
    CHECK(processor.Builds() == builds && scene.EditorUntouched() && CapeUntouched(scene));
}

// 처리기 등록과 정체성(정적 처리기와 다름).
TEST(SkeletalMeshCook_Registration) {
    CookScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    SkeletalMeshCookProcessor processor;
    CHECK(RegisterSkeletalMeshCookProcessors(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterSkeletalMeshCookProcessors(&processor, table));
    auto found = table.Find(TypeIdOf<SkeletalMesh>());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
    CHECK(processor.Identity().processor != StaticMeshCookProcessorId.processor &&
          SkeletalMeshNuggetProcessorId.version != StaticMeshNuggetProcessorId.version);
}

} // namespace skeletal_mesh_cook_tests_file
