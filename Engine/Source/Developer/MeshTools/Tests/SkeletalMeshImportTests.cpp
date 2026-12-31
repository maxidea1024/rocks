#include "SkinnedMeshTestSupport.h"

#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MorphShapeImport.h>
#include <MeshTools/SkeletalMeshImport.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/Test.h>

// 스킨 메시 임포트 서비스 시험이다(Docs/Design/MeshAnimationAssets 6.7.3절): 필드 채우기(원본
// bulk가 출력 bulk로, 메시 본·슬롯·소켓·가중치 프로필·LOD 설정·플랫폼 값, renderData 비움),
// 스켈레톤 세 경우(보조 출력 — 메시 본으로 만듦, 기존 스켈레톤 — 본이 다 있으면 참조만·모자라면
// EditAsset으로 더함, 묶음 구성원 — 모자라면 MissingSkeletonBones), 병합 충돌, 검증 실패의
// 코드·detail(저장 전 — bulk를 넘기지 않음), 재임포트 보존과 replaceSettingsOnReimport, 천(6.7.3절
// 6 — 쓰기·검증·재임포트 보존).
using namespace rocks;
namespace skeletal_mesh_import_tests_file {

using namespace rocks::skinned_mesh_test;

namespace {

constexpr AssetId MaterialAsset{Guid{0x4d41540000000000ull, 11}};
constexpr AssetId BakePoseAsset{Guid{0x4d41540000000000ull, 12}};
constexpr AssetId BakeOverrideAsset{Guid{0x4d41540000000000ull, 13}};
constexpr AssetId SkeletonAsset{Guid{0x534b454c00000000ull, 12}};
constexpr AssetId PhysicsAssetId{Guid{0x5048590000000000ull, 13}};
// 표에 없는 physics asset id다(OpenAsset이 MissingDependency로 실패한다).
constexpr AssetId MissingPhysicsAsset{Guid{0x5048590000000000ull, 14}};
// 표에 있는 머티리얼 id를 스켈레톤으로 잘못 준다(TypeMismatch).
constexpr AssetId WrongSkeleton = MaterialAsset;
// 시험 메시 본 수다(사슬 ba → bb, 정점은 모두 bb).
constexpr uint32 TestBones = 2;

// 가짜 임포트 문맥이다: 주 출력은 미리 만든 메시, 보조 출력 "Skeleton"은 미리 만든 스켈레톤, bulk는
// 메모리, OpenAsset·EditAsset은 표(EditAsset은 부른 id를 기록한다), 묶음 구성원 표.
class FakeContext final : public AssetImportContext {
public:
    FakeContext(ObjectRegistry& registry, ObjectHandle output, ObjectHandle skeleton,
                Allocator& allocator, bool reimport = false) noexcept
        : bulk(allocator), registry_(registry), access_(registry.OwnerAccess()), output_(output),
          skeleton_(skeleton), reimport_(reimport) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return {};
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return reimport_;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        if (key.IsEmpty() && type == TypeIdOf<SkeletalMesh>()) {
            return Result<ObjectHandle>::Success(output_);
        }

        if (key == StringView("Skeleton") && type == TypeIdOf<Skeleton>()) {
            ++skeletonOutputs;
            return Result<ObjectHandle>::Success(skeleton_);
        }

        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 원본은 앞 임포트 문맥의 bulk에 있다(previous — 없으면 이 문맥의 bulk).
    Result<PackageBulkSource*> OutputBulk(ObjectHandle target) noexcept override {
        ++bulkReads;
        return target == output_
                   ? Result<PackageBulkSource*>::Success(previous != nullptr ? previous : &bulk)
                   : Result<PackageBulkSource*>::Failure(ErrorCode::InvalidArgument);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle target, Array<uint8>&& raw) noexcept override {
        if (target != output_) {
            return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
        }

        ++addedBulks;
        return bulk.Add(Move(raw));
    }

    // 마지막 경고를 남긴다.
    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        ++warnCount;
        warnCode = code;
        warnDetail = detail;
        return Result<void>::Success();
    }

    // 첫 진단만 남긴다(서비스는 실패마다 Fail을 한 번 부른다).
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        ++failCount;
        if (failCount == 1) {
            failCode = code;
            failDetail = detail;
        }

        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        for (usize index = 0; index < count; ++index) {
            if (ids[index] == asset) {
                return Result<ObjectHandle>::Success(handles[index]);
            }
        }

        (void)Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId asset) noexcept override {
        ++edits;
        lastEdited = asset;
        return OpenAsset(asset);
    }

    usize GroupSize() const noexcept override {
        return members;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize index) const noexcept override {
        return index == 1 && members > 1 ? memberSkeleton : AssetId{};
    }

    void Add(AssetId id, ObjectHandle handle) noexcept {
        ids[count] = id;
        handles[count] = handle;
        ++count;
    }

    MemoryBulkSource bulk;
    MemoryBulkSource* previous = nullptr;
    uint32 bulkReads = 0;
    uint32 addedBulks = 0;
    uint32 failCount = 0;
    uint32 edits = 0;
    uint32 skeletonOutputs = 0;
    AssetId lastEdited{};
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;
    uint32 warnCount = 0;
    AssetDiagnosticCode warnCode = AssetDiagnosticCode::None;
    uint64 warnDetail = 0;
    AssetId ids[4];
    ObjectHandle handles[4];
    usize count = 0;
    // 묶음 크기와 구성원 1의 id다(구성원 스켈레톤 시험).
    usize members = 1;
    AssetId memberSkeleton{};

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle output_;
    ObjectHandle skeleton_;
    bool reimport_;
};

struct ImportScene {
    ImportScene() noexcept : types(allocator), registration(types, allocator), names(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() &&
                RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x534b4d49ull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        ready = ready && registry.Get() != nullptr && Make<SkeletalMesh>(mesh, meshRoot) &&
                Make<Skeleton>(auxiliary, auxiliaryRoot) &&
                Make<Skeleton>(existing, existingRoot) && Make<Material>(material, materialRoot) &&
                Make<PhysicsAsset>(physics, physicsRoot);
        ready = ready && mesh_source_test::BuildQuad(source) &&
                RigidWeights(source, 1) != MeshNoAttribute;
    }

    ~ImportScene() noexcept {
        meshRoot.Reset();
        auxiliaryRoot.Reset();
        existingRoot.Reset();
        materialRoot.Reset();
        physicsRoot.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    template <class T, class R>
    bool Make(ObjectHandle& handle, R& root) noexcept {
        auto made = registry->NewObject<T>(registry->OwnerAccess(), TypeIdOf<T>());
        if (!made) {
            return false;
        }

        handle = made.Value().Handle();
        root = Move(made.Value());
        return true;
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        auto borrowed = registry->ResolveForWrite<T>(registry->OwnerAccess(), handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    SkeletalMesh* Mesh() noexcept {
        return Get<SkeletalMesh>(mesh);
    }

    // 기존 스켈레톤에 본 count개 사슬(ba, bb, …)을 둔다.
    bool SetExisting(uint32 count) noexcept {
        Skeleton* skeleton = Get<Skeleton>(existing);
        if (skeleton == nullptr) {
            return false;
        }

        skeleton->bones.bones.Clear();
        skeleton->bones.referencePose.Clear();
        skeleton->retargetModes.Clear();
        if (!ChainBones(names, count, skeleton->bones)) {
            return false;
        }

        for (uint32 bone = 0; bone < count; ++bone) {
            if (!skeleton->retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
                return false;
            }
        }

        return true;
    }

    usize ExistingBones() noexcept {
        Skeleton* skeleton = Get<Skeleton>(existing);
        return skeleton != nullptr ? skeleton->bones.bones.Size() : 0;
    }

    void AddReferences(FakeContext& context) noexcept {
        context.Add(MaterialAsset, material);
        context.Add(SkeletonAsset, existing);
        context.Add(PhysicsAssetId, physics);
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    MeshSource source{allocator};
    ObjectHandle mesh{};
    ObjectHandle auxiliary{};
    ObjectHandle existing{};
    ObjectHandle material{};
    ObjectHandle physics{};
    RootRef<SkeletalMesh> meshRoot;
    RootRef<Skeleton> auxiliaryRoot;
    RootRef<Skeleton> existingRoot;
    RootRef<Material> materialRoot;
    RootRef<PhysicsAsset> physicsRoot;
    bool ready = false;
};

// 시험 메시 본(사슬 ba → bb — ChainBones·LetterName과 같은 이름·pose)이다.
struct TestBoneList {
    TestBoneList() noexcept {
        for (uint32 bone = 0; bone < TestBones; ++bone) {
            bones[bone].name = bone == 0 ? StringView("ba") : StringView("bb");
            bones[bone].parentIndex = bone == 0 ? NoParentBone : static_cast<int32>(bone - 1);
            bones[bone].referencePose = animation_test::PoseFor(bone);
        }
    }

    SkeletonImportBone bones[TestBones];
};

SkeletalMeshImportSpec Basic(const SkeletalMeshImportLod& lod, const TestBoneList& list) noexcept {
    SkeletalMeshImportSpec spec;
    spec.lods = Span<const SkeletalMeshImportLod>(&lod, 1);
    spec.bones = Span<const SkeletonImportBone>(list.bones);
    return spec;
}

// Interchange 임포트 시험의 reader다: 본 둘에 붙은 스킨 사각형.
Result<void> ReadSkinnedQuad(Span<const AssetImportSource>,
                             mesh_import::InterchangeMesh& mesh) noexcept {
    mesh.skinned = true;
    const bool built =
        mesh_source_test::BuildQuad(mesh.source) && mesh.AddBone("Root", NoParentBone, Mat4d{}) &&
        mesh.AddBone("Tip", 0, Mat4d{}) && RigidWeights(mesh.source, 1) != MeshNoAttribute;
    return built ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 시험 천의 칠한 MaxDistance 값이다(정점 0은 고정).
constexpr float ImportClothMaxDistance = 5.0f;

// 삼각형 하나(본 0에 영향 하나) LOD를 clothLods개 가진 천이다. lodMap은 메시 LOD meshLods개에
// 천 LOD 0, 1, …을 차례로 두고 남는 칸은 ClothNoLod다. LOD마다 MaxDistance map을 칠한다.
bool MakeImportCloth(ClothingData& cloth, ImportScene& scene, StringView name, usize clothLods,
                     usize meshLods) noexcept {
    cloth.name = scene.Intern(name);
    cloth.config.density = 2.0f;
    bool ready = cloth.usedBoneNames.TryPushBack(scene.Intern("ba")).IsOk() &&
                 cloth.usedBoneIndices.TryPushBack(0).IsOk();
    for (usize index = 0; ready && index < clothLods; ++index) {
        ClothingLod lod(scene.allocator);
        ClothWeightMap map(scene.allocator);
        map.target = ClothWeightTarget::MaxDistance;
        map.enabled = true;
        for (uint32 vertex = 0; ready && vertex < 3; ++vertex) {
            ClothVertexBones bones;
            bones.influenceCount = 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            ready = lod.simMesh.positions.TryPushBack(Vec3(vertex * 10.0f, 0.0f, 0.0f)).IsOk() &&
                    lod.simMesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)).IsOk() &&
                    lod.simMesh.boneData.TryPushBack(bones).IsOk() &&
                    lod.simMesh.indices.TryPushBack(vertex).IsOk() &&
                    map.values.TryPushBack(vertex == 0 ? 0.0f : ImportClothMaxDistance).IsOk();
        }

        lod.simMesh.maxBoneWeights = 1;
        ready = ready && lod.weightMaps.TryPushBack(Move(map)).IsOk() &&
                cloth.lods.TryPushBack(Move(lod)).IsOk();
    }

    for (usize lod = 0; ready && lod < meshLods; ++lod) {
        ready =
            cloth.lodMap.TryPushBack(lod < clothLods ? static_cast<int32>(lod) : ClothNoLod).IsOk();
    }

    return ready;
}

} // namespace

// 필드 채우기(스켈레톤 null — 보조 출력을 메시 본으로 만든다): 원본 bulk가 출력 bulk로
// 옮겨지고(출력 bulk에서 Load가 같은 메시), 메시 본·스켈레톤 참조·슬롯·소켓·가중치 프로필·LOD
// 설정·플랫폼 값이 채워지고 renderData는 빈다.
TEST(SkeletalMeshImport_FillsFields) {
    ImportScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(context);
    TestBoneList list;
    const int32 map[] = {SkeletalMeshNoMaterialRemap, 0};
    const StringView removes[] = {"bb"};
    const StaticMeshImportFloat screens[] = {{"Android", 0.5f}};
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    lod.lodHysteresis = 0.2f;
    lod.lodMaterialMap = map;
    lod.bonesToRemove = removes;
    const int32 priorities[] = {1, 0};
    lod.sectionsToPrioritize = priorities;
    lod.bakePose = BakePoseAsset;
    lod.bakePoseOverride = BakeOverrideAsset;
    lod.screenSizePerPlatform = screens;
    lod.build.useHighPrecisionSkinWeights = true;
    const StaticMeshImportSlot slots[] = {{"Body", "BodyImported", MaterialAsset, {}, {}}};
    SkeletonImportSocket socket;
    socket.name = "Hand";
    socket.boneName = "bb";
    socket.relativeLocation = Vec3d(1.0, 2.0, 3.0);
    const SkeletonImportSocket sockets[] = {socket};
    const SkeletalMeshImportBool defaults[] = {{"Android", true}};
    SkeletalMeshImportProfile profile;
    profile.name = "Cloth";
    profile.defaultProfilePerPlatform = defaults;
    profile.defaultProfileFromLod = 1;
    const SkeletalMeshImportProfile profiles[] = {profile};
    const StaticMeshImportInt minLods[] = {{"Android", 1}};
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.slots = slots;
    spec.sockets = sockets;
    spec.skinWeightProfiles = profiles;
    // 스켈레톤에 없는 연결 본도 그대로 남긴다.
    const StringView linked[] = {"bb", "Missing"};
    const SkeletonImportCurve curves[] = {
        {.name = "Glow", .isMaterial = true, .linkedBones = linked, .maxLod = 1},
        {.name = "Smile", .isMorphTarget = true}};
    spec.minLod = 0;
    spec.minLodPerPlatform = minLods;
    spec.positiveBoundsExtension = Vec3d(0.0, 0.0, 5.0);
    spec.curves = curves;
    REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    CHECK(context.failCount == 0 && context.skeletonOutputs == 1 && context.edits == 0 &&
          context.addedBulks > 0);
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->skeleton.Handle() == scene.auxiliary && mesh->bones.bones.Size() == TestBones &&
          mesh->bones.bones[1].parentIndex == 0);
    const Skeleton* skeleton = scene.Get<Skeleton>(scene.auxiliary);
    REQUIRE(skeleton != nullptr);
    CHECK(skeleton->bones.bones.Size() == TestBones &&
          skeleton->bones.bones[1].name == mesh->bones.bones[1].name);
    REQUIRE(mesh->sourceLods.Size() == 1);
    const SkeletalMeshSourceLod& source = mesh->sourceLods[0];
    CHECK(source.hasSource && !source.hasBakedSource && source.lodHysteresis == 0.2f &&
          source.lodMaterialMap.Size() == 2 && source.lodMaterialMap[1] == 0 &&
          source.bonesToRemove.Size() == 1 && source.bonesToRemove[0] == scene.Intern("bb") &&
          source.build.useHighPrecisionSkinWeights &&
          source.screenSize.defaultValue == SkeletalMeshSourceLod::DefaultScreenSize &&
          source.screenSize.perPlatform.Count() == 1);
    CHECK(source.sectionsToPrioritize.Size() == 2 && source.sectionsToPrioritize[0] == 1 &&
          source.bakePose.asset == BakePoseAsset && source.bakePose.objectPath.IsEmpty() &&
          source.bakePoseOverride.asset == BakeOverrideAsset);
    MeshSource loaded(scene.allocator);
    CHECK(loaded.Load(source.source, context.bulk, scene.names));
    CHECK(loaded.Count(MeshElement::Vertex) == 4);
    REQUIRE(mesh->materialSlots.Size() == 1);
    CHECK(mesh->materialSlots[0].slotName == scene.Intern("Body") &&
          mesh->materialSlots[0].material.Handle() == scene.material);
    REQUIRE(mesh->sockets.Size() == 1);
    CHECK(mesh->sockets[0].boneName == scene.Intern("bb") &&
          mesh->sockets[0].relativeLocation.z == 3.0);
    REQUIRE(mesh->skinWeightProfiles.Size() == 1);
    CHECK(mesh->skinWeightProfiles[0].name == scene.Intern("Cloth") &&
          !mesh->skinWeightProfiles[0].defaultProfile.defaultValue &&
          mesh->skinWeightProfiles[0].defaultProfile.perPlatform.Count() == 1 &&
          mesh->skinWeightProfiles[0].defaultProfileFromLod.defaultValue == 1);
    CHECK(mesh->minLod.perPlatform.Count() == 1 && mesh->positiveBoundsExtension.z == 5.0 &&
          mesh->renderData.lods.IsEmpty());
    REQUIRE(mesh->curves.Size() == 2 && mesh->curves[0].linkedBones.Size() == 2);
    CHECK(mesh->curves[0].name == scene.Intern("Glow") && mesh->curves[0].isMaterial &&
          !mesh->curves[0].isMorphTarget && mesh->curves[0].maxLod == 1 &&
          mesh->curves[0].linkedBones[1] == scene.Intern("Missing"));
    CHECK(mesh->curves[1].name == scene.Intern("Smile") && mesh->curves[1].isMorphTarget &&
          mesh->curves[1].maxLod == 255 && skeleton->curves.IsEmpty());
}

// 파일에서 넣은 LOD 0은 줄이지 않는다(축소 설정의 기본값은 절반으로 줄이는 것이다 — UE
// InterchangeSkeletalMeshFactory.cpp AddLodInfo). 재임포트는 사용자가 정한 축소를 지킨다.
TEST(SkeletalMeshImport_InterchangeDoesNotReduce) {
    ImportScene scene;
    REQUIRE(scene.ready);
    FakeContext first(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    REQUIRE(mesh_import::ImportInterchange(first, TypeIdOf<SkeletalMesh>(), ReadSkinnedQuad));
    SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 1);
    SkeletalMeshSourceLod& lod = mesh->sourceLods[0];
    CHECK(!IsSkeletalMeshLodGenerated(lod, 0) && lod.reduction.percentTriangles == 1.0f &&
          lod.reduction.percentVertices == 1.0f && lod.reduction.baseLod == 0 &&
          lod.lodHysteresis == 0.02f);
    lod.reduction.percentTriangles = 0.3f;

    FakeContext again(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    again.previous = &first.bulk;
    REQUIRE(mesh_import::ImportInterchange(again, TypeIdOf<SkeletalMesh>(), ReadSkinnedQuad));
    mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 1);
    CHECK(mesh->sourceLods[0].reduction.percentTriangles == 0.3f);
}

// 기존 스켈레톤: 메시 본이 모두 있으면 참조만(EditAsset 없음), 모자라면 EditAsset으로 고쳐 본을
// 더한다(기존 본 번호 유지). 보조 출력은 만들지 않는다.
TEST(SkeletalMeshImport_ExistingSkeleton) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.skeleton = SkeletonAsset;
    {
        REQUIRE(scene.SetExisting(TestBones));
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
        CHECK(context.edits == 0 && context.skeletonOutputs == 0 &&
              scene.Mesh()->skeleton.Handle() == scene.existing &&
              scene.ExistingBones() == TestBones);
    }

    {
        REQUIRE(scene.SetExisting(1));
        Skeleton* before = scene.Get<Skeleton>(scene.existing);
        REQUIRE(before != nullptr);
        before->sockets.Clear();
        BoneSocket kept;
        kept.name = scene.Intern("Kept");
        kept.boneName = scene.Intern("ba");
        REQUIRE(before->sockets.TryPushBack(kept));
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
        CHECK(context.edits == 1 && context.lastEdited == SkeletonAsset &&
              scene.ExistingBones() == TestBones &&
              scene.Mesh()->skeleton.Handle() == scene.existing);
        const Skeleton* after = scene.Get<Skeleton>(scene.existing);
        REQUIRE(after != nullptr);
        CHECK(after->sockets.Size() == 1 && after->sockets[0].name == scene.Intern("Kept") &&
              after->retargetModes.Size() == TestBones &&
              after->retargetModes[1] == BoneTranslationRetarget::Animation);
    }

    // 없는 스켈레톤 id는 문맥의 MissingDependency다.
    {
        SkeletalMeshImportSpec missing = spec;
        missing.skeleton = AssetId{Guid{0x534b454c00000000ull, 99}};
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        CHECK(ImportSkeletalMesh(context, scene.mesh, missing).Error() == ErrorCode::NotFound);
        CHECK(context.failCode == AssetDiagnosticCode::MissingDependency &&
              context.addedBulks == 0);
    }
}

// 병합 뒤 스켈레톤 검증: 기존 스켈레톤의 가상 본 이름과 같은 메시 본을 더하면 본 계층 병합은
// 통과하지만 ValidateSkeleton이 InvalidSkeletonData(DuplicateVirtualBone)로 거부한다.
TEST(SkeletalMeshImport_MergeValidatesSkeleton) {
    ImportScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetExisting(1));
    {
        Skeleton* skeleton = scene.Get<Skeleton>(scene.existing);
        REQUIRE(skeleton != nullptr);
        VirtualBone virtualBone;
        virtualBone.sourceBone = scene.Intern("ba");
        virtualBone.targetBone = scene.Intern("ba");
        virtualBone.name = scene.Intern("VB bb");
        REQUIRE(skeleton->virtualBones.TryPushBack(virtualBone));
    }

    TestBoneList list;
    list.bones[1].name = "VB bb";
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.skeleton = SkeletonAsset;
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(context);
    SkeletonDiagnostic failure;
    CHECK(!ImportSkeletalMesh(context, scene.mesh, spec, nullptr, &failure));
    CHECK(context.failCode == AssetDiagnosticCode::InvalidSkeletonData &&
          failure.issue == SkeletonIssue::DuplicateVirtualBone && context.edits == 1);
}

// 새 임포트는 옛 값을 남기지 않는다(채워진 메시에 새 임포트 — 슬롯·소켓·프로필·섹션 정보 없음).
// 섹션 정보: 채우기, 재임포트에서 명세가 비면 옛 값 유지.
TEST(SkeletalMeshImport_NewImportReplacesAndSections) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const StaticMeshImportSlot slots[] = {{"Body", "Body", MaterialAsset, {}, {}}};
    SkeletonImportSocket hand;
    hand.name = "Hand";
    hand.boneName = "bb";
    const SkeletonImportSocket sockets[] = {hand};
    SkeletalMeshImportProfile cloth;
    cloth.name = "Cloth";
    const SkeletalMeshImportProfile profiles[] = {cloth};
    MeshSectionInfoEntry entry;
    entry.info.castShadow = false;
    const MeshSectionInfoEntry sections[] = {entry};
    SkeletalMeshImportSpec full = Basic(lod, list);
    full.slots = slots;
    full.sockets = sockets;
    full.skinWeightProfiles = profiles;
    full.sectionInfo = sections;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, full));
    }

    CHECK(scene.Mesh()->sectionInfo.Size() == 1 && !scene.Mesh()->sectionInfo[0].info.castShadow);
    SkeletalMeshImportSpec bare = Basic(lod, list);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, bare));
    }

    CHECK(scene.Mesh()->sectionInfo.Size() == 1);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, bare));
    }

    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->materialSlots.Size() == 0 && mesh->sockets.IsEmpty() &&
          mesh->skinWeightProfiles.IsEmpty() && mesh->sectionInfo.IsEmpty());
}

// 재임포트의 본 변화: 보조 스켈레톤은 새 본을 병합해 더하고, 본이 빠진 메시는 그 본의 옛 소켓을
// 버린다(UE 소켓 복원과 같다 — 남은 본과 스켈레톤의 가상 본에 붙은 소켓은 둔다).
TEST(SkeletalMeshImport_ReimportBoneChanges) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletonImportSocket hand;
    hand.name = "Hand";
    hand.boneName = "bb";
    SkeletonImportSocket root;
    root.name = "Root";
    root.boneName = "ba";
    const SkeletonImportSocket sockets[] = {hand, root};
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.sockets = sockets;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    }

    // 본 셋(ba → bb → bc): 보조 스켈레톤이 bc를 더한다.
    SkeletonImportBone three[3] = {list.bones[0], list.bones[1], list.bones[1]};
    three[2].name = "bc";
    three[2].parentIndex = 1;
    SkeletalMeshImportSpec more = Basic(lod, list);
    more.bones = three;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, more));
    }

    const Skeleton* skeleton = scene.Get<Skeleton>(scene.auxiliary);
    REQUIRE(skeleton != nullptr);
    CHECK(skeleton->bones.bones.Size() == 3 && scene.Mesh()->bones.bones.Size() == 3 &&
          scene.Mesh()->sockets.Size() == 2);

    // 본 하나(ba)뿐인 메시(정점은 본 0): Hand(bb) 소켓은 버리고 Root와 가상 본의 소켓은 둔다.
    Skeleton* shared = scene.Get<Skeleton>(scene.auxiliary);
    SkeletalMesh* edited = scene.Get<SkeletalMesh>(scene.mesh);
    REQUIRE(shared != nullptr && edited != nullptr);
    VirtualBone virtualBone;
    virtualBone.sourceBone = scene.Intern("ba");
    virtualBone.targetBone = scene.Intern("bb");
    virtualBone.name = scene.Intern("VB bb");
    REQUIRE(shared->virtualBones.TryPushBack(virtualBone));
    BoneSocket onVirtual;
    onVirtual.name = scene.Intern("OnVirtual");
    onVirtual.boneName = virtualBone.name;
    REQUIRE(edited->sockets.TryPushBack(onVirtual));
    MeshSource rigid(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(rigid) && RigidWeights(rigid, 0) != MeshNoAttribute);
    SkeletalMeshImportLod single;
    single.source = &rigid;
    SkeletalMeshImportSpec fewer = Basic(single, list);
    fewer.bones = Span<const SkeletonImportBone>(list.bones, 1);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, fewer));
    }

    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sockets.Size() == 2);
    CHECK(mesh->sockets[0].name == scene.Intern("Root") &&
          mesh->sockets[1].name == scene.Intern("OnVirtual") && mesh->bones.bones.Size() == 1);
}

// 재임포트는 형상·스킨 가중치를 따로 읽은 파일의 기록을 지키고 마지막 내용만 전체로 되돌린다
// (Docs/Design/MeshEditor 11장 MXD22).
TEST(SkeletalMeshImport_ReimportKeepsContentSources) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const SkeletalMeshImportSpec spec = Basic(lod, list);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    }

    SkeletalMeshContentSources& sources = scene.Mesh()->contentSources;
    CHECK(sources.geometry.path.IsEmpty() && sources.skinWeights.path.IsEmpty() &&
          sources.last == SkeletalMeshContent::All);
    REQUIRE(sources.geometry.path.TryAssign("Art/Body.glb") &&
            sources.skinWeights.path.TryAssign("Art/Skin.glb"));
    sources.last = SkeletalMeshContent::Geometry;
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    scene.AddReferences(context);
    REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    CHECK(sources.geometry.path.View() == "Art/Body.glb" &&
          sources.skinWeights.path.View() == "Art/Skin.glb" &&
          sources.last == SkeletalMeshContent::All);
}

// 재임포트는 파일로 넣은 morph target을 새 원본으로 옮긴다(Docs/Design/MeshEditor 17.10절 MX9f3 4).
// 토폴로지가 다르면 기록과 함께 빠지고 경고한다. 설정까지 바꾸는 재임포트는 남기지 않는다.
TEST(SkeletalMeshImport_ReimportCarriesMorphs) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    FakeContext first(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(first);
    REQUIRE(ImportSkeletalMesh(first, scene.mesh, spec));

    // 편집기가 넣은 것처럼 morph와 기록을 둔다.
    MeshSource edited(scene.allocator);
    MeshSource shape(scene.allocator);
    REQUIRE(edited.CopyFrom(scene.source) && shape.CopyFrom(scene.source));
    shape.Positions()[2].z += 3.0f;
    REQUIRE(WriteMorphShape(shape, "Smile", MorphShapeNormals::Ignore, edited));
    const Name smile = scene.Intern("Smile");
    {
        SkeletalMeshSourceLod& target = scene.Mesh()->sourceLods[0];
        MeshSourceData data(scene.allocator);
        REQUIRE(edited.Store(first.bulk, scene.names, data));
        target.source = Move(data);
        SkeletalMeshMorphFile file(scene.allocator);
        file.morph = smile;
        REQUIRE(file.file.path.TryAssign("Art/Smile.glb") &&
                target.morphFiles.TryPushBack(Move(file)));
    }

    const auto holdsSmile = [&](FakeContext& context) noexcept {
        MeshSource read(scene.allocator);
        CHECK(read.Load(scene.Mesh()->sourceLods[0].source, context.bulk, scene.names));
        return HasMorphShape(read, "Smile");
    };
    FakeContext second(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    second.previous = &first.bulk;
    scene.AddReferences(second);
    REQUIRE(ImportSkeletalMesh(second, scene.mesh, spec));
    {
        const auto& files = scene.Mesh()->sourceLods[0].morphFiles;
        REQUIRE(files.Size() == 1u);
        CHECK(files[0].morph == smile && files[0].file.path.View() == "Art/Smile.glb" &&
              second.warnCount == 0 && holdsSmile(second));
    }

    // 정점이 하나 많은 파일이다.
    MeshSource larger(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(larger) && larger.AddVertex(Vec3(1.0f, 1.0f, 1.0f)) &&
            RigidWeights(larger, 1) != MeshNoAttribute);
    SkeletalMeshImportLod changed;
    changed.source = &larger;
    const SkeletalMeshImportSpec other = Basic(changed, list);
    FakeContext third(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    third.previous = &second.bulk;
    scene.AddReferences(third);
    REQUIRE(ImportSkeletalMesh(third, scene.mesh, other));
    CHECK(third.warnCount == 1 && third.warnCode == AssetDiagnosticCode::ImportedMorphDropped &&
          third.warnDetail == 0 && scene.Mesh()->sourceLods[0].morphFiles.IsEmpty() &&
          !holdsSmile(third));

    // 설정까지 바꾸면 옛 기록을 보지 않는다.
    SkeletalMeshMorphFile file(scene.allocator);
    file.morph = smile;
    REQUIRE(scene.Mesh()->sourceLods[0].morphFiles.TryPushBack(Move(file)));
    spec.replaceSettingsOnReimport = true;
    FakeContext fourth(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    fourth.previous = &third.bulk;
    scene.AddReferences(fourth);
    REQUIRE(ImportSkeletalMesh(fourth, scene.mesh, spec));
    CHECK(fourth.warnCount == 0 && fourth.bulkReads == 0 &&
          scene.Mesh()->sourceLods[0].morphFiles.IsEmpty());
}

// 새 파일에 없는 LOD는 빠지므로 그 LOD에 파일로 넣은 morph마다 경고한다. 따로 넣은 LOD는 남는다.
TEST(SkeletalMeshImport_ReimportWithFewerLodsDropsMorphs) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lods[2];
    lods[0].source = &scene.source;
    lods[1].source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lods[0], list);
    spec.lods = lods;
    FakeContext first(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(first);
    REQUIRE(ImportSkeletalMesh(first, scene.mesh, spec));
    REQUIRE(scene.Mesh()->sourceLods.Size() == 2u && scene.Mesh()->sourceLods[1].importedWithBase);
    const auto record = [&]() noexcept {
        SkeletalMeshMorphFile file(scene.allocator);
        file.morph = scene.Intern("Smile");
        return scene.Mesh()->sourceLods[1].morphFiles.TryPushBack(Move(file)).IsOk();
    };
    REQUIRE(record());

    const SkeletalMeshImportSpec fewer = Basic(lods[0], list);
    FakeContext second(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    second.previous = &first.bulk;
    scene.AddReferences(second);
    REQUIRE(ImportSkeletalMesh(second, scene.mesh, fewer));
    CHECK(second.warnCount == 1 && second.warnCode == AssetDiagnosticCode::ImportedMorphDropped &&
          second.warnDetail == 1 && scene.Mesh()->sourceLods.Size() == 1u);
}

// 재임포트는 따로 넣은 LOD를 남기고 본 번호를 이름으로 다시 맞춘다(Docs/Design/MeshEditor 10장
// MXD19): 본이 그대로면 원본을 읽지 않고, 차례가 바뀌면 영향을 고쳐 다시 쓰며, 영향이 쓰는 본이
// 없으면 LOD를 빼고 경고한다. 천 lodMap은 당겨진 LOD를 따라간다.
TEST(SkeletalMeshImport_ReimportKeepsAddedLods) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    ClothingData cape(scene.allocator);
    REQUIRE(MakeImportCloth(cape, scene, "Cape", 3, 3));
    const SkeletalMeshImportCloth cloths[] = {{&cape, {}}};
    SkeletalMeshImportLod lods[3];
    for (SkeletalMeshImportLod& lod : lods) {
        lod.source = &scene.source;
    }

    SkeletalMeshImportSpec spec = Basic(lods[0], list);
    spec.lods = lods;
    spec.clothing = cloths;
    FakeContext first(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(first);
    REQUIRE(ImportSkeletalMesh(first, scene.mesh, spec));
    // LOD 2는 사용자가 따로 넣은 것이다(정점은 본 1 bb에 묶였다).
    scene.Mesh()->sourceLods[2].importedWithBase = false;
    scene.Mesh()->sourceLods[2].reduction.baseLod = 2;
    REQUIRE(scene.Mesh()->sourceLods[2].lodMaterialMap.TryPushBack(-1));

    // 본이 그대로인 LOD 하나 파일: LOD 2가 1로 당겨지고 원본은 읽지 않는다. LOD 1의 천은 잘린다.
    SkeletalMeshImportSpec single = Basic(lods[0], list);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, single));
        CHECK(context.bulkReads == 0 && context.warnCount == 1 &&
              context.warnCode == AssetDiagnosticCode::ClothLodMapTrimmed);
    }

    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 2 && mesh->clothing.Size() == 1);
        CHECK(!mesh->sourceLods[1].importedWithBase && mesh->sourceLods[1].reduction.baseLod == 1);
        // 덮어쓰지 않는 칸(-1)은 그대로다.
        REQUIRE(mesh->sourceLods[1].lodMaterialMap.Size() == 1);
        CHECK(mesh->sourceLods[1].lodMaterialMap[0] == -1);
        const Array<int32>& lodMap = mesh->clothing[0].lodMap;
        CHECK(lodMap.Size() == 2 && lodMap[0] == 0 && lodMap[1] == 2);
    }

    // 본 차례가 ba → bc, ba → bb로 바뀐 파일: 따로 넣은 LOD의 영향이 본 2를 가리킨다.
    SkeletonImportBone three[3] = {list.bones[0], list.bones[1], list.bones[1]};
    three[1].name = "bc";
    three[2].parentIndex = 0;
    MeshSource rigid(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(rigid) && RigidWeights(rigid, 0) != MeshNoAttribute);
    SkeletalMeshImportLod base;
    base.source = &rigid;
    SkeletalMeshImportSpec reordered = Basic(base, list);
    reordered.bones = three;
    FakeContext second(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    second.previous = &first.bulk;
    scene.AddReferences(second);
    REQUIRE(ImportSkeletalMesh(second, scene.mesh, reordered));
    CHECK(second.warnCount == 0 && second.bulkReads == 1);
    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 2);
        MeshSource kept(scene.allocator);
        REQUIRE(kept.Load(mesh->sourceLods[1].source, second.bulk, scene.names));
        const uint32 weights =
            kept.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
        REQUIRE(weights != MeshNoAttribute && kept.Influences(weights, 0).Size() == 1);
        CHECK(kept.Influences(weights, 0)[0].boneIndex == 2);
    }

    // bb가 없는 파일: 따로 넣은 LOD를 빼고 경고한다.
    SkeletalMeshImportSpec fewer = Basic(base, list);
    fewer.bones = Span<const SkeletonImportBone>(list.bones, 1);
    FakeContext third(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
    third.previous = &second.bulk;
    scene.AddReferences(third);
    REQUIRE(ImportSkeletalMesh(third, scene.mesh, fewer));
    // 마지막 경고는 빠진 LOD의 천 칸이 잘린 것이다.
    CHECK(third.warnCount == 2 && third.warnCode == AssetDiagnosticCode::ClothLodMapTrimmed &&
          scene.Mesh()->sourceLods.Size() == 1);
}

// 묶음 구성원 스켈레톤은 고치지 않는다: 본이 모자라면 SkeletonMismatch(MissingSkeletonBones,
// detail = 첫 모자란 메시 본). 본이 다 있으면 참조한다.
TEST(SkeletalMeshImport_MemberSkeleton) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.skeleton = SkeletonAsset;
    REQUIRE(scene.SetExisting(1));
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(context);
    context.members = 2;
    context.memberSkeleton = SkeletonAsset;
    SkeletonDiagnostic failure;
    CHECK(ImportSkeletalMesh(context, scene.mesh, spec, nullptr, &failure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(context.failCode == AssetDiagnosticCode::SkeletonMismatch && context.failDetail == 1 &&
          failure.issue == SkeletonIssue::MissingSkeletonBones && context.edits == 0 &&
          scene.ExistingBones() == 1 && context.addedBulks == 0);
    REQUIRE(scene.SetExisting(TestBones));
    FakeContext complete(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(complete);
    complete.members = 2;
    complete.memberSkeleton = SkeletonAsset;
    REQUIRE(ImportSkeletalMesh(complete, scene.mesh, spec));
    CHECK(complete.edits == 0 && scene.Mesh()->skeleton.Handle() == scene.existing);
}

// 병합 충돌(같은 이름 본의 부모 사슬이 다름)은 SkeletonMismatch(ParentChainMismatch)이고 스켈레톤을
// 고치지 않는다.
TEST(SkeletalMeshImport_MergeConflict) {
    ImportScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetExisting(1));
    {
        Skeleton* skeleton = scene.Get<Skeleton>(scene.existing);
        REQUIRE(skeleton != nullptr);
        // 스켈레톤: ba → x → bb (메시는 ba → bb).
        REQUIRE(AddBone(scene.names, skeleton->bones, 0, Transform::Identity()));
        skeleton->bones.bones[1].name = scene.Intern("x");
        REQUIRE(AddBone(scene.names, skeleton->bones, 1, Transform::Identity()));
        skeleton->bones.bones[2].name = scene.Intern("bb");
        REQUIRE(skeleton->retargetModes.TryPushBack(BoneTranslationRetarget::Animation) &&
                skeleton->retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
    }

    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.skeleton = SkeletonAsset;
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(context);
    SkeletonDiagnostic failure;
    CHECK(!ImportSkeletalMesh(context, scene.mesh, spec, nullptr, &failure));
    CHECK(context.failCode == AssetDiagnosticCode::SkeletonMismatch &&
          failure.issue == SkeletonIssue::ParentChainMismatch && context.edits == 0 &&
          scene.ExistingBones() == 3);
}

// 검증 실패(코드·detail, 저장 전 — bulk를 넘기지 않는다): LOD 0개·9개, 원본 없음, 메시 본 0개
// (EmptyMeshHierarchy)·계층 위반(InvalidSkeletonData), 원본 영향 번호 ≥ 본 수(원본 검증), 머티리얼
// 맵 −2, 소켓 본이 메시 본에 없음, 프로필 이름 겹침, 스켈레톤이 Skeleton이 아님(TypeMismatch,
// detail = 슬롯 수 × 2), output이 SkeletalMesh가 아님.
TEST(SkeletalMeshImport_Rejects) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const auto rejects = [&](const SkeletalMeshImportSpec& spec, AssetDiagnosticCode code,
                             uint64 detail, ObjectHandle output = {}) noexcept {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        const bool failed =
            !ImportSkeletalMesh(context, output.IsNull() ? scene.mesh : output, spec);
        return failed && context.failCode == code && context.failDetail == detail &&
               context.failCount == 1 && context.addedBulks == 0;
    };

    SkeletalMeshImportSpec empty = Basic(lod, list);
    empty.lods = {};
    CHECK(rejects(empty, AssetDiagnosticCode::InvalidSetting, 0));
    SkeletalMeshImportLod many[SkeletalMeshMaxLods + 1];
    for (SkeletalMeshImportLod& one : many) {
        one.source = &scene.source;
    }

    SkeletalMeshImportSpec tooMany = Basic(lod, list);
    tooMany.lods = many;
    CHECK(rejects(tooMany, AssetDiagnosticCode::InvalidSetting, SkeletalMeshMaxLods + 1));
    SkeletalMeshImportLod none;
    CHECK(rejects(Basic(none, list), AssetDiagnosticCode::InvalidSetting, 0));
    const SkeletalMeshImportLod secondMissing[] = {lod, none};
    SkeletalMeshImportSpec second = Basic(lod, list);
    second.lods = secondMissing;
    CHECK(rejects(second, AssetDiagnosticCode::InvalidSetting, 1));
    const StaticMeshImportFloat emptyKey[] = {{"", 0.5f}};
    SkeletalMeshImportLod keyed;
    keyed.source = &scene.source;
    keyed.screenSizePerPlatform = emptyKey;
    CHECK(rejects(Basic(keyed, list), AssetDiagnosticCode::InvalidSetting, 0));
    MeshSectionInfoEntry outside;
    outside.lod = 1;
    const MeshSectionInfoEntry badSections[] = {outside};
    SkeletalMeshImportSpec sectionSpec = Basic(lod, list);
    sectionSpec.sectionInfo = badSections;
    CHECK(rejects(sectionSpec, AssetDiagnosticCode::InvalidSetting, 0));

    SkeletalMeshImportSpec noBones = Basic(lod, list);
    noBones.bones = {};
    CHECK(rejects(noBones, AssetDiagnosticCode::SkeletonMismatch, 0));
    TestBoneList cyclic;
    cyclic.bones[0].parentIndex = 1;
    CHECK(rejects(Basic(lod, cyclic), AssetDiagnosticCode::InvalidSkeletonData, 0));

    // 본 하나뿐이면 원본의 영향 번호 1이 범위 밖이다.
    SkeletalMeshImportSpec oneBone = Basic(lod, list);
    oneBone.bones = Span<const SkeletonImportBone>(list.bones, 1);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        MeshDiagnostic meshFailure;
        CHECK(!ImportSkeletalMesh(context, scene.mesh, oneBone, &meshFailure));
        CHECK(context.failCode == meshFailure.code && context.failDetail == 0 &&
              context.failCode != AssetDiagnosticCode::None && context.addedBulks == 0);
    }

    const int32 badMap[] = {-2};
    SkeletalMeshImportLod mapped;
    mapped.source = &scene.source;
    mapped.lodMaterialMap = badMap;
    CHECK(rejects(Basic(mapped, list), AssetDiagnosticCode::InvalidSetting, 0));

    SkeletonImportSocket lost;
    lost.name = "Lost";
    lost.boneName = "nowhere";
    const SkeletonImportSocket sockets[] = {lost};
    SkeletalMeshImportSpec socketSpec = Basic(lod, list);
    socketSpec.sockets = sockets;
    CHECK(rejects(socketSpec, AssetDiagnosticCode::InvalidSetting, 0));
    SkeletonImportSocket hand;
    hand.name = "Hand";
    hand.boneName = "bb";
    const SkeletonImportSocket sameName[] = {hand, hand};
    SkeletalMeshImportSpec duplicateSockets = Basic(lod, list);
    duplicateSockets.sockets = sameName;
    CHECK(rejects(duplicateSockets, AssetDiagnosticCode::InvalidSetting, 1));

    SkeletalMeshImportProfile cloth;
    cloth.name = "Cloth";
    const SkeletalMeshImportProfile twice[] = {cloth, cloth};
    SkeletalMeshImportSpec profileSpec = Basic(lod, list);
    profileSpec.skinWeightProfiles = twice;
    CHECK(rejects(profileSpec, AssetDiagnosticCode::InvalidSetting, 1));

    // 커브 이름은 대소문자를 무시하고 겹칠 수 없고 비울 수 없다.
    const SkeletonImportCurve sameCurves[] = {{.name = "Smile"}, {.name = "smile"}};
    SkeletalMeshImportSpec curveSpec = Basic(lod, list);
    curveSpec.curves = sameCurves;
    CHECK(rejects(curveSpec, AssetDiagnosticCode::InvalidSetting, 1));
    const SkeletonImportCurve noName[] = {{.name = ""}};
    curveSpec.curves = noName;
    CHECK(rejects(curveSpec, AssetDiagnosticCode::InvalidSetting, 0));

    const StaticMeshImportSlot slots[] = {{"Body", "Body", {}, {}, {}}};
    SkeletalMeshImportSpec wrong = Basic(lod, list);
    wrong.slots = slots;
    wrong.skeleton = WrongSkeleton;
    CHECK(rejects(wrong, AssetDiagnosticCode::TypeMismatch, 2));

    CHECK(rejects(Basic(lod, list), AssetDiagnosticCode::TypeMismatch, 0, scene.existing));
}

// 재임포트: 보존(슬롯 이름·머티리얼, LOD 설정, 옛 소켓 + 명세의 새 이름, 같은 이름 프로필의 기본
// 설정, bounds 확장·minLod)과 명세 값(원본 데이터·본·프로필 목록), replaceSettingsOnReimport면
// 설정도 명세 값.
TEST(SkeletalMeshImport_ReimportPreservesEdits) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    lod.lodHysteresis = 0.1f;
    const StaticMeshImportSlot slots[] = {{"Body", "BodyImported", MaterialAsset, {}, {}}};
    SkeletonImportSocket hand;
    hand.name = "Hand";
    hand.boneName = "bb";
    const SkeletonImportSocket sockets[] = {hand};
    SkeletalMeshImportProfile cloth;
    cloth.name = "Cloth";
    const SkeletalMeshImportProfile profiles[] = {cloth};
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.slots = slots;
    spec.sockets = sockets;
    spec.skinWeightProfiles = profiles;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    }

    // 사용자 편집.
    {
        SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        mesh->materialSlots[0].slotName = scene.Intern("Renamed");
        mesh->sourceLods[0].lodHysteresis = 0.7f;
        REQUIRE(mesh->sourceLods[0].sectionsToPrioritize.TryPushBack(0) &&
                mesh->sourceLods[0].bakePose.TryAssign(BakePoseAsset, "") &&
                mesh->sourceLods[0].bakePoseOverride.TryAssign(BakeOverrideAsset, ""));
        mesh->sourceLods[0].build.useHighPrecisionSkinWeights = true;
        mesh->skinWeightProfiles[0].defaultProfile.defaultValue = true;
        mesh->sockets[0].relativeLocation = Vec3d(9.0, 0.0, 0.0);
        mesh->positiveBoundsExtension = Vec3d(0.0, 0.0, 7.0);
        SkeletonCurveInfo curve(scene.allocator);
        curve.name = scene.Intern("Smile");
        curve.maxLod = 3;
        REQUIRE(curve.linkedBones.TryPushBack(scene.Intern("bb")) &&
                mesh->curves.TryPushBack(Move(curve)));
    }

    SkeletonImportSocket foot;
    foot.name = "Foot";
    foot.boneName = "ba";
    const SkeletonImportSocket moreSockets[] = {hand, foot};
    SkeletalMeshImportLod again = lod;
    again.lodHysteresis = 0.3f;
    SkeletalMeshImportSpec next = Basic(again, list);
    next.slots = slots;
    next.sockets = moreSockets;
    next.skinWeightProfiles = profiles;
    const SkeletonImportCurve curves[] = {{.name = "Smile", .isMorphTarget = true},
                                          {.name = "Glow", .isMaterial = true}};
    next.curves = curves;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, next));
    }

    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        CHECK(mesh->materialSlots[0].slotName == scene.Intern("Renamed") &&
              mesh->sourceLods[0].lodHysteresis == 0.7f &&
              mesh->sourceLods[0].build.useHighPrecisionSkinWeights &&
              mesh->skinWeightProfiles[0].defaultProfile.defaultValue &&
              mesh->positiveBoundsExtension.z == 7.0);
        const SkeletalMeshSourceLod& kept = mesh->sourceLods[0];
        CHECK(kept.sectionsToPrioritize.Size() == 1 && kept.sectionsToPrioritize[0] == 0 &&
              kept.bakePose.asset == BakePoseAsset &&
              kept.bakePoseOverride.asset == BakeOverrideAsset);
        REQUIRE(mesh->sockets.Size() == 2);
        CHECK(mesh->sockets[0].relativeLocation.x == 9.0 &&
              mesh->sockets[1].name == scene.Intern("Foot"));
        // 커브 정보는 스켈레톤처럼 합친다: 표시만 더하고 연결 본과 Max LOD는 둔다.
        REQUIRE(mesh->curves.Size() == 2);
        CHECK(mesh->curves[0].name == scene.Intern("Smile") && mesh->curves[0].isMorphTarget &&
              mesh->curves[0].maxLod == 3 && mesh->curves[0].linkedBones.Size() == 1);
        CHECK(mesh->curves[1].name == scene.Intern("Glow") && mesh->curves[1].isMaterial);
    }

    next.replaceSettingsOnReimport = true;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportSkeletalMesh(context, scene.mesh, next));
    }

    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->sourceLods[0].lodHysteresis == 0.3f &&
          !mesh->sourceLods[0].build.useHighPrecisionSkinWeights &&
          !mesh->skinWeightProfiles[0].defaultProfile.defaultValue &&
          mesh->positiveBoundsExtension.z == 0.0 && mesh->sockets.Size() == 2 &&
          mesh->sockets[0].relativeLocation.x == 0.0);
    CHECK(mesh->sourceLods[0].sectionsToPrioritize.IsEmpty() &&
          mesh->sourceLods[0].bakePose.IsNull() && mesh->sourceLods[0].bakePoseOverride.IsNull());
    REQUIRE(mesh->curves.Size() == 2);
    CHECK(mesh->curves[0].maxLod == 255 && mesh->curves[0].linkedBones.IsEmpty());
}

// 천 쓰기(6.7.3절 6): 천 둘의 이름·설정·LOD·칠한 map(EditorOnly도 복사), physics asset 참조(둘째는
// 비움), LOD 바인딩이 메시에 옮겨지고 로드 검증을 지난다.
TEST(SkeletalMeshImport_ClothFills) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    ClothingData cape(scene.allocator);
    ClothingData skirt(scene.allocator);
    REQUIRE(MakeImportCloth(cape, scene, "Cape", 1, 1));
    REQUIRE(MakeImportCloth(skirt, scene, "Skirt", 1, 1));
    skirt.config.density = 3.0f;
    const SkeletalMeshImportCloth cloths[] = {{&cape, PhysicsAssetId}, {&skirt, {}}};
    const SkeletalMeshClothBinding bindings[] = {{0, 1, 0}, {2, 0, 0}};
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    lod.clothBindings = bindings;
    SkeletalMeshImportSpec spec = Basic(lod, list);
    spec.clothing = cloths;
    FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
    scene.AddReferences(context);
    REQUIRE(ImportSkeletalMesh(context, scene.mesh, spec));
    CHECK(context.failCount == 0 && context.warnCount == 0);
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->clothing.Size() == 2);
    const ClothingData& first = mesh->clothing[0];
    const ClothingData& second = mesh->clothing[1];
    CHECK(first.name == scene.Intern("Cape") && second.name == scene.Intern("Skirt") &&
          first.config.density == 2.0f && second.config.density == 3.0f);
    CHECK(first.physicsAsset.Handle() == scene.physics && second.physicsAsset.Handle().IsNull());
    REQUIRE(first.lods.Size() == 1 && first.lods[0].weightMaps.Size() == 1);
    const ClothWeightMap& map = first.lods[0].weightMaps[0];
    CHECK(map.enabled && map.target == ClothWeightTarget::MaxDistance && map.values.Size() == 3 &&
          map.values[0] == 0.0f && map.values[2] == ImportClothMaxDistance);
    CHECK(first.lods[0].simMesh.positions.Size() == 3 && first.lodMap.Size() == 1 &&
          first.lodMap[0] == 0 && first.usedBoneNames.Size() == 1);
    REQUIRE(mesh->sourceLods.Size() == 1);
    const Array<SkeletalMeshClothBinding>& stored = mesh->sourceLods[0].clothBindings;
    REQUIRE(stored.Size() == 2);
    CHECK(stored[0].section == 0 && stored[0].dataIndex == 1 && stored[1].section == 2 &&
          stored[1].dataIndex == 0 && stored[1].clothLod == 0);
    CHECK(ValidateSkeletalMeshClothing(*mesh));
}

// 천 검증 실패(저장 전 — 메시 천·bulk 그대로): null data(InvalidSetting, detail = 천 번호), 이름
// 겹침(InvalidMeshData, ClothName, detail = 천 번호), lodMap 길이 ≠ LOD 수(ClothLodMap), 바인딩
// clothLod 어긋남·천 없는 바인딩(ClothSourceBinding, detail = 원본 LOD), 없는 physics asset id
// (OpenAsset의 MissingDependency 그대로).
TEST(SkeletalMeshImport_ClothRejects) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    ClothingData cape(scene.allocator);
    ClothingData twin(scene.allocator);
    ClothingData longMap(scene.allocator);
    REQUIRE(MakeImportCloth(cape, scene, "Cape", 1, 1));
    REQUIRE(MakeImportCloth(twin, scene, "Cape", 1, 1));
    REQUIRE(MakeImportCloth(longMap, scene, "Long", 1, 2));
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const auto rejects = [&](Span<const SkeletalMeshImportCloth> cloths,
                             Span<const SkeletalMeshClothBinding> bindings,
                             AssetDiagnosticCode code, uint64 detail, MeshIssue issue) noexcept {
        SkeletalMeshImportLod bound = lod;
        bound.clothBindings = bindings;
        SkeletalMeshImportSpec spec = Basic(bound, list);
        spec.clothing = cloths;
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator);
        scene.AddReferences(context);
        MeshDiagnostic failure;
        failure.issue = MeshIssue::None;
        const bool failed = !ImportSkeletalMesh(context, scene.mesh, spec, &failure);
        const SkeletalMesh* mesh = scene.Mesh();
        return failed && context.failCode == code && context.failDetail == detail &&
               context.failCount == 1 && context.addedBulks == 0 && failure.issue == issue &&
               mesh != nullptr && mesh->clothing.IsEmpty() && mesh->sourceLods.IsEmpty();
    };

    const SkeletalMeshImportCloth nullData[] = {{&cape, {}}, {nullptr, {}}};
    CHECK(rejects(nullData, {}, AssetDiagnosticCode::InvalidSetting, 1, MeshIssue::None));
    const SkeletalMeshImportCloth sameName[] = {{&cape, {}}, {&twin, {}}};
    CHECK(rejects(sameName, {}, AssetDiagnosticCode::InvalidMeshData, 1, MeshIssue::ClothName));
    const SkeletalMeshImportCloth wrongLength[] = {{&longMap, {}}};
    CHECK(
        rejects(wrongLength, {}, AssetDiagnosticCode::InvalidMeshData, 0, MeshIssue::ClothLodMap));
    const SkeletalMeshImportCloth one[] = {{&cape, {}}};
    const SkeletalMeshClothBinding wrongLod[] = {{0, 0, 1}};
    CHECK(rejects(one, wrongLod, AssetDiagnosticCode::InvalidMeshData, 0,
                  MeshIssue::ClothSourceBinding));
    const SkeletalMeshClothBinding orphan[] = {{0, 0, 0}};
    CHECK(rejects({}, orphan, AssetDiagnosticCode::InvalidMeshData, 0,
                  MeshIssue::ClothSourceBinding));
    const SkeletalMeshImportCloth missing[] = {{&cape, MissingPhysicsAsset}};
    CHECK(rejects(missing, {}, AssetDiagnosticCode::MissingDependency, 0, MeshIssue::None));
}

// 천 재임포트(6.7.3절 6): 보존이면 명세 천을 버리고 옛 천·바인딩을 둔다 — LOD가 줄면 lodMap을
// 자르고(쓰던 칸이면 Warning ClothLodMapTrimmed, detail = 천 번호), 늘면 ClothNoLod를 붙인다.
// replaceSettingsOnReimport면 명세 값(천 없는 명세면 천·바인딩이 빈다).
TEST(SkeletalMeshImport_ClothReimport) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    ClothingData cape(scene.allocator);
    ClothingData other(scene.allocator);
    REQUIRE(MakeImportCloth(cape, scene, "Cape", 2, 2));
    REQUIRE(MakeImportCloth(other, scene, "Other", 1, 1));
    const SkeletalMeshImportCloth cloths[] = {{&cape, PhysicsAssetId}};
    const SkeletalMeshImportCloth replacement[] = {{&other, {}}};
    const SkeletalMeshClothBinding first[] = {{0, 0, 0}};
    const SkeletalMeshClothBinding second[] = {{0, 0, 1}};
    SkeletalMeshImportLod lods[3];
    for (SkeletalMeshImportLod& lod : lods) {
        lod.source = &scene.source;
    }

    lods[0].clothBindings = first;
    lods[1].clothBindings = second;
    // 한 번의 임포트 결과다(문맥은 그 안에서 만들고 버린다).
    struct ImportRun {
        bool ok = false;
        uint32 warnCount = 0;
        AssetDiagnosticCode warnCode = AssetDiagnosticCode::None;
        uint64 warnDetail = 0;
    };

    const auto import = [&](usize lodCount, Span<const SkeletalMeshImportCloth> clothing,
                            bool reimport, bool replace) noexcept {
        SkeletalMeshImportSpec spec = Basic(lods[0], list);
        spec.lods = Span<const SkeletalMeshImportLod>(lods, lodCount);
        spec.clothing = clothing;
        spec.replaceSettingsOnReimport = replace;
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator,
                            reimport);
        scene.AddReferences(context);
        ImportRun run;
        run.ok = ImportSkeletalMesh(context, scene.mesh, spec).IsOk();
        run.warnCount = context.warnCount;
        run.warnCode = context.warnCode;
        run.warnDetail = context.warnDetail;
        return run;
    };

    REQUIRE(import(2, cloths, false, false).ok);

    // 보존 재임포트, LOD 하나 — 명세의 다른 천은 버리고 lodMap [0, 1] → [0](경고 하나).
    const ImportRun trimmed = import(1, replacement, true, false);
    REQUIRE(trimmed.ok);
    CHECK(trimmed.warnCount == 1 && trimmed.warnCode == AssetDiagnosticCode::ClothLodMapTrimmed &&
          trimmed.warnDetail == 0);
    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        REQUIRE(mesh->clothing.Size() == 1 && mesh->sourceLods.Size() == 1);
        CHECK(mesh->clothing[0].name == scene.Intern("Cape") &&
              mesh->clothing[0].physicsAsset.Handle() == scene.physics &&
              mesh->clothing[0].lodMap.Size() == 1 && mesh->clothing[0].lodMap[0] == 0 &&
              mesh->sourceLods[0].clothBindings.Size() == 1);
        CHECK(ValidateSkeletalMeshClothing(*mesh));
    }

    // 보존 재임포트, LOD 셋 — lodMap [0] → [0, NoLod, NoLod](경고 없음), LOD 0 바인딩만 남는다.
    const ImportRun extended = import(3, {}, true, false);
    REQUIRE(extended.ok);
    CHECK(extended.warnCount == 0);
    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        REQUIRE(mesh->clothing.Size() == 1 && mesh->sourceLods.Size() == 3);
        const Array<int32>& lodMap = mesh->clothing[0].lodMap;
        CHECK(lodMap.Size() == 3 && lodMap[0] == 0 && lodMap[1] == ClothNoLod &&
              lodMap[2] == ClothNoLod);
        CHECK(mesh->sourceLods[0].clothBindings.Size() == 1 &&
              mesh->sourceLods[1].clothBindings.IsEmpty() &&
              mesh->sourceLods[2].clothBindings.IsEmpty());
        CHECK(ValidateSkeletalMeshClothing(*mesh));
    }

    // 교체 재임포트 — 명세 천(Other, 바인딩 없음)으로 바뀐다.
    lods[0].clothBindings = {};
    REQUIRE(import(1, replacement, true, true).ok);
    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        REQUIRE(mesh->clothing.Size() == 1);
        CHECK(mesh->clothing[0].name == scene.Intern("Other") &&
              mesh->clothing[0].physicsAsset.Handle().IsNull() &&
              mesh->sourceLods[0].clothBindings.IsEmpty());
    }

    // 천 없는 교체 재임포트 — 천이 빈다.
    REQUIRE(import(1, {}, true, true).ok);
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->clothing.IsEmpty() && mesh->sourceLods[0].clothBindings.IsEmpty());
}

// 보존 재임포트는 옛 천의 본 번호를 새 본 이름으로 다시 찾는다(UE RefreshBoneMapping — 없는
// 이름은 루트 0, 6.7.3절 6). 기준 본은 옛 본 이름으로 다시 찾는다.
TEST(SkeletalMeshImport_ClothBoneRemap) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    ClothingData cape(scene.allocator);
    REQUIRE(MakeImportCloth(cape, scene, "Cape", 1, 1));
    // 번호가 이름과 어긋난 천(bb → 0, 없는 zz → 1)과 기준 본 1(bb)이다.
    cape.usedBoneIndices[0] = 0;
    cape.usedBoneNames[0] = scene.Intern("bb");
    REQUIRE(cape.usedBoneNames.TryPushBack(scene.Intern("zz")).IsOk() &&
            cape.usedBoneIndices.TryPushBack(1).IsOk());
    cape.referenceBoneIndex = 1;
    const SkeletalMeshImportCloth cloths[] = {{&cape, PhysicsAssetId}};
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const auto import = [&](bool reimport) noexcept {
        SkeletalMeshImportSpec spec = Basic(lod, list);
        spec.clothing = cloths;
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator,
                            reimport);
        scene.AddReferences(context);
        return ImportSkeletalMesh(context, scene.mesh, spec).IsOk();
    };

    REQUIRE(import(false));
    {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr && mesh->clothing.Size() == 1);
        const Array<int32>& used = mesh->clothing[0].usedBoneIndices;
        CHECK(used.Size() == 2 && used[0] == 0 && used[1] == 1);
    }

    REQUIRE(import(true));
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 1);
    const ClothingData& kept = mesh->clothing[0];
    CHECK(kept.usedBoneIndices.Size() == 2 && kept.usedBoneIndices[0] == 1 &&
          kept.usedBoneIndices[1] == 0 && kept.referenceBoneIndex == 1);
    CHECK(ValidateSkeletalMeshClothing(*mesh));
}

// 메시 물리 에셋(6.7.3절 5): 새 임포트는 명세 값, 보존 재임포트는 옛 참조, 교체 재임포트는 명세
// 값(null이면 비움)이다. PhysicsAsset이 아니면 TypeMismatch(detail = 슬롯 수 × 2 + 1)이고, 못 여는
// id는 문맥의 오류다. 보존 재임포트는 명세의 물리 에셋을 열지 않는다.
TEST(SkeletalMeshImport_PhysicsAsset) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    struct ImportRun {
        bool ok = false;
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        uint64 detail = 0;
    };

    usize slots = 0;
    const auto import = [&](AssetId physics, bool reimport, bool replace) noexcept {
        SkeletalMeshImportSpec spec = Basic(lod, list);
        spec.physicsAsset = physics;
        spec.replaceSettingsOnReimport = replace;
        slots = spec.slots.Size();
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator,
                            reimport);
        scene.AddReferences(context);
        ImportRun run;
        run.ok = ImportSkeletalMesh(context, scene.mesh, spec).IsOk();
        run.code = context.failCode;
        run.detail = context.failDetail;
        return run;
    };
    const auto linked = [&]() noexcept {
        const SkeletalMesh* mesh = scene.Mesh();
        return mesh != nullptr ? mesh->physicsAsset.Handle() : ObjectHandle{};
    };

    const ImportRun wrong = import(MaterialAsset, false, false);
    CHECK(!wrong.ok && wrong.code == AssetDiagnosticCode::TypeMismatch &&
          wrong.detail == slots * 2 + 1);
    const ImportRun missing = import(MissingPhysicsAsset, false, false);
    CHECK(!missing.ok && missing.code == AssetDiagnosticCode::MissingDependency);
    CHECK(linked().IsNull());

    REQUIRE(import(PhysicsAssetId, false, false).ok);
    CHECK(linked() == scene.physics);
    REQUIRE(import({}, true, false).ok);
    CHECK(linked() == scene.physics);
    REQUIRE(import(MissingPhysicsAsset, true, false).ok);
    CHECK(linked() == scene.physics);
    REQUIRE(import({}, true, true).ok);
    CHECK(linked().IsNull());
    REQUIRE(import(PhysicsAssetId, true, true).ok);
    CHECK(linked() == scene.physics);
}

// LOD 설정 에셋(6.7.3절 5)도 물리 에셋과 같은 규칙이다. LOD 값은 명세의 것이고 에셋의 값을 여기서
// 적용하지 않는다. 타입이 다르면 TypeMismatch(detail = 슬롯 수 × 2 + 2)다.
TEST(SkeletalMeshImport_LodSettings) {
    constexpr AssetId SettingsId{Guid{0x4c4f440000000000ull, 21}};
    ImportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle settings;
    RootRef<SkeletalMeshLodSettings> settingsRoot;
    REQUIRE(scene.Make<SkeletalMeshLodSettings>(settings, settingsRoot));
    SkeletalMeshLodPreset preset(scene.allocator);
    preset.screenSize.defaultValue = 0.125f;
    REQUIRE(scene.Get<SkeletalMeshLodSettings>(settings)->lods.TryPushBack(Move(preset)));
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    lod.screenSize = 0.5f;
    usize slots = 0;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    uint64 detail = 0;
    const auto import = [&](AssetId id, bool reimport, bool replace) noexcept {
        SkeletalMeshImportSpec spec = Basic(lod, list);
        spec.lodSettings = id;
        spec.replaceSettingsOnReimport = replace;
        slots = spec.slots.Size();
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator,
                            reimport);
        scene.AddReferences(context);
        context.Add(SettingsId, settings);
        const bool done = ImportSkeletalMesh(context, scene.mesh, spec).IsOk();
        code = context.failCode;
        detail = context.failDetail;
        return done;
    };
    const auto linked = [&]() noexcept {
        const SkeletalMesh* mesh = scene.Mesh();
        return mesh != nullptr ? mesh->lodSettings.Handle() : ObjectHandle{};
    };

    CHECK(!import(PhysicsAssetId, false, false) && code == AssetDiagnosticCode::TypeMismatch &&
          detail == slots * 2 + 2);
    CHECK(linked().IsNull());
    REQUIRE(import(SettingsId, false, false));
    CHECK(linked() == settings && scene.Mesh()->sourceLods[0].screenSize.defaultValue == 0.5f);
    REQUIRE(import({}, true, false));
    CHECK(linked() == settings);
    REQUIRE(import({}, true, true));
    CHECK(linked().IsNull());
}

// 표본 영역과 LOD 표본 flag(Plume 9.21.7절): 새 임포트는 명세 값(빈 이름은 None, 메시에 없는 뼈
// 이름도 받음), 보존 재임포트는 옛 영역·flag, replaceSettingsOnReimport면 명세 값이다.
TEST(SkeletalMeshImport_SamplingRegions) {
    ImportScene scene;
    REQUIRE(scene.ready);
    TestBoneList list;
    SkeletalMeshImportLod lod;
    lod.source = &scene.source;
    const StringView materials[] = {"Skin", ""};
    const SkeletalMeshImportBoneFilter bones[] = {{"bb", false, false}, {"tail", true, true}};
    SkeletalMeshImportRegion regions[2];
    regions[0].name = "Arms";
    regions[0].lodIndex = 3;
    regions[0].supportUniformlyDistributedSampling = true;
    regions[0].materialFilters = Span<const StringView>(materials);
    regions[0].boneFilters = Span<const SkeletalMeshImportBoneFilter>(bones);
    const auto import = [&](Span<const SkeletalMeshImportRegion> given, bool flag, bool reimport,
                            bool replace) noexcept {
        lod.supportUniformlyDistributedSampling = flag;
        SkeletalMeshImportSpec spec = Basic(lod, list);
        spec.samplingRegions = given;
        spec.replaceSettingsOnReimport = replace;
        FakeContext context(*scene.registry, scene.mesh, scene.auxiliary, scene.allocator,
                            reimport);
        scene.AddReferences(context);
        return ImportSkeletalMesh(context, scene.mesh, spec).IsOk();
    };

    REQUIRE(import(Span<const SkeletalMeshImportRegion>(regions), true, false, false));
    const auto checkImported = [&]() noexcept {
        const SkeletalMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        CHECK(mesh->sourceLods[0].supportUniformlyDistributedSampling);
        REQUIRE(mesh->samplingRegions.Size() == 2);
        const SkeletalMeshSamplingRegion& arms = mesh->samplingRegions[0];
        CHECK(arms.name == scene.Intern("Arms") && arms.lodIndex == 3 &&
              arms.supportUniformlyDistributedSampling);
        REQUIRE(arms.materialFilters.Size() == 2 && arms.boneFilters.Size() == 2);
        CHECK(arms.materialFilters[0].materialName == scene.Intern("Skin") &&
              arms.materialFilters[1].materialName == Name{});
        CHECK(arms.boneFilters[0].boneName == scene.Intern("bb") &&
              !arms.boneFilters[0].includeOrExclude && !arms.boneFilters[0].applyToChildren);
        CHECK(arms.boneFilters[1].boneName == scene.Intern("tail") &&
              arms.boneFilters[1].includeOrExclude && arms.boneFilters[1].applyToChildren);
        const SkeletalMeshSamplingRegion& plain = mesh->samplingRegions[1];
        CHECK(plain.name == Name{} && plain.lodIndex == -1 &&
              !plain.supportUniformlyDistributedSampling && plain.materialFilters.IsEmpty() &&
              plain.boneFilters.IsEmpty());
    };
    checkImported();

    // 보존 재임포트: 명세에 영역이 없고 flag가 거짓이어도 옛 값이 남는다.
    REQUIRE(import({}, false, true, false));
    checkImported();
    // 바꾸는 재임포트: 명세 값이다.
    REQUIRE(import({}, false, true, true));
    CHECK(scene.Mesh()->samplingRegions.IsEmpty() &&
          !scene.Mesh()->sourceLods[0].supportUniformlyDistributedSampling);
}

} // namespace skeletal_mesh_import_tests_file
