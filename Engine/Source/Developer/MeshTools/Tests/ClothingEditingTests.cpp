#include "MeshToolsTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshTools/Clothing/ClothBoneCook.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 천 편집 함수 층 시험이다(Docs/Design/MeshEditor 4.4절 MX3·5장): 섹션에서 천·천 LOD 만들기(용접·
// 고정밀 가중치·이름 규칙·공유 설정·예산 경고·baked 생성 LOD·섹션 disabled), 묶기·풀기(UE 순서의
// 거부 셋·기준 본), 천 지우기·마지막 LOD 지우기·이름 바꾸기, 마스크 연산(시뮬레이션 메시 map
// 동기화), 실패하면 메시 바이트(에디터 패키지 직렬화)가 그대로. 성공한 연산마다 천 검증을 본다.
using namespace rocks;
namespace clothing_editing_tests_file {

using namespace rocks::skinned_mesh_test;

namespace {

constexpr AssetId MeshAsset{Guid{0x434c454400000000ull, 1}};
constexpr AssetId PhysicsPackageAsset{Guid{0x434c454400000000ull, 2}};
constexpr AssetId OtherAsset{Guid{0x434c454400000000ull, 3}};
// 시험 메시 본 수다(사슬 ba → bb → bc → bd).
constexpr uint32 EditBones = 4;
// 섹션 0 격자의 용접 뒤 정점 수다(3 × 3 — 이음매 정점 하나는 정점 4에 붙는다).
constexpr uint32 GridVertices = 9;
// baked 생성 LOD 1의 높이다(원본은 z = 0).
constexpr float BakedHeight = 50.0f;
constexpr uint16 FirstWeight = 40000;
constexpr uint16 SecondWeight = BoneWeightTotal - FirstWeight;

// 섹션 0은 3 × 3 격자(간격 10, 정점 13은 정점 4와 같은 위치의 이음매), 섹션 1은 x 100의 사각형이다.
// 격자 첫 줄과 섹션 1은 본 rowBone 하나, 나머지는 (bc 40000, bd 25535)다.
bool BuildClothMesh(MeshSource& mesh, float height, uint16 rowBone) noexcept {
    Vec3 positions[14];
    for (uint32 vertex = 0; vertex < 9; ++vertex) {
        positions[vertex] = Vec3(static_cast<float>(vertex % 3) * 10.0f,
                                 static_cast<float>(vertex / 3) * 10.0f, height);
    }

    // 격자 줄(y 0·10)에 두지 않는다. 가장 가까운 격자 점이 꼭짓점이면 마스크 옮기기의 비율 하나가
    // 1이 되어 그 꼭짓점 값이 그대로 온다(UE와 같다).
    positions[9] = Vec3(100.0f, 3.0f, height);
    positions[10] = Vec3(110.0f, 3.0f, height);
    positions[11] = Vec3(110.0f, 8.0f, height);
    positions[12] = Vec3(100.0f, 8.0f, height);
    positions[13] = positions[4];
    const uint32 q0[] = {0, 1, 4, 3};
    const uint32 q1[] = {1, 2, 5, 4};
    const uint32 q2[] = {3, 4, 7, 6};
    const uint32 q3[] = {13, 5, 8, 7};
    const uint32 body[] = {9, 10, 11, 12};
    const mesh_tools_test::PolygonSpec polygons[] = {{q0, 0}, {q1, 0}, {q2, 0}, {q3, 0}, {body, 1}};
    if (!mesh_tools_test::BuildPolygonMesh(mesh, positions, polygons, 2, true)) {
        return false;
    }

    const uint32 weights = AddWeights(mesh, MeshAttributeName::SkinWeights);
    for (uint32 vertex = 0; weights != MeshNoAttribute && vertex < 14; ++vertex) {
        const bool rigid = vertex < 3 || (vertex >= 9 && vertex <= 12);
        const BoneInfluence single[] = {{rowBone, BoneWeightTotal}};
        const BoneInfluence pair[] = {{2, FirstWeight}, {3, SecondWeight}};
        const Span<const BoneInfluence> influences =
            rigid ? Span<const BoneInfluence>(single) : Span<const BoneInfluence>(pair);
        if (!SetWeights(mesh, weights, vertex, influences)) {
            return false;
        }
    }

    return weights != MeshNoAttribute;
}

// Mesh·PhysicsAssets 타입을 등록한 패키지 정책 Registry 둘이다. 원본 Registry에서 메시(원본 LOD 둘
// — LOD 1은 baked가 있는 생성 LOD)를 만들어 에디터 패키지로 쓰고, 에디터 Registry에 로드해 편집한다
// (원본 bulk는 로드한 Package가 가진다 — 편집기와 같은 상태).
struct EditScene {
    EditScene() noexcept
        : allocator(backing), types(allocator), registration(types, allocator), names(allocator),
          bulk(allocator), warnings(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() &&
                RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x434c4544ull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x434c4544ull, 2}, options);
        if (made && other) {
            source = Move(made.Value());
            editor = Move(other.Value());
        }

        ready = ready && source.Get() != nullptr && editor.Get() != nullptr && Build() && Load();
    }

    ~EditScene() noexcept {
        physicsPackage.Reset();
        loadedRoot.Reset();
        sourcePackage.Reset();
        editor.Reset();
        source.Reset();
        CHECK(registration.Unregister());
    }

    bool Build() noexcept {
        const ObjectAccessContext access = source->OwnerAccess();
        auto made = NewPackage(*source, access, MeshAsset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        sourcePackage = Move(made.Value());
        auto created = source->NewObject<SkeletalMesh>(access, TypeIdOf<SkeletalMesh>(),
                                                       sourcePackage.Handle(), "");
        if (!created) {
            return false;
        }

        const ObjectHandle handle = created.Value().Handle();
        auto borrowed = source->ResolveForWrite<SkeletalMesh>(access, handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        SkeletalMesh& mesh = *value.Value();
        for (uint32 slot = 0; slot < 2; ++slot) {
            if (!source->AddElement(access, handle, mesh.materialSlots)) {
                return false;
            }
        }

        if (!ChainBones(names, EditBones, mesh.bones)) {
            return false;
        }

        MeshSource grid(allocator);
        MeshSource baked(allocator);
        if (!BuildClothMesh(grid, 0.0f, 1) || !BuildClothMesh(baked, BakedHeight, 0)) {
            return false;
        }

        for (uint32 index = 0; index < 2; ++index) {
            SkeletalMeshSourceLod lod(allocator);
            lod.hasSource = true;
            lod.reduction.percentTriangles = index == 0 ? 1.0f : 0.5f;
            lod.reduction.percentVertices = 1.0f;
            lod.hasBakedSource = index == 1;
            if (!grid.Store(bulk, names, lod.source) ||
                (index == 1 && !baked.Store(bulk, names, lod.bakedSource)) ||
                !mesh.sourceLods.TryPushBack(Move(lod))) {
                return false;
            }
        }

        return true;
    }

    bool Load() noexcept {
        PackageWriteOptions write = asset_test::EditorOptions();
        write.bulkSource = &bulk;
        Array<uint8> bytes = asset_test::Write(allocator, *source, sourcePackage.Handle(), write);
        if (bytes.IsEmpty()) {
            return false;
        }

        access = editor->OwnerAccess();
        auto made =
            UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *editor, types, access,
                                                 asset_test::LoadOptions(PackageKind::Editor));
        if (!made) {
            return false;
        }

        UniquePtr<PackageLoadState> state = Move(made.Value());
        if (!state->Prepare(Move(bytes), nullptr)) {
            return false;
        }

        ConstructionContext transaction(*editor, access);
        PackageLoadState* pointers[1] = {state.Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)) ||
            !state->BindEvents()) {
            return false;
        }

        loadedRoot = Move(roots[0]);
        packageHandle = handles[0];
        auto child = editor->FindChild(access, packageHandle, "");
        if (!child) {
            return false;
        }

        mesh = child.Value();
        auto borrowed = editor->Resolve<Package>(access, packageHandle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        package = value ? value.Value() : nullptr;
        return package != nullptr;
    }

    // 에디터 Registry에 physics asset(자기 패키지)을 만든다.
    ObjectHandle MakePhysicsAsset() noexcept {
        auto made = NewPackage(*editor, access, PhysicsPackageAsset, PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        physicsPackage = Move(made.Value());
        auto created = editor->NewObject<PhysicsAsset>(access, TypeIdOf<PhysicsAsset>(),
                                                       physicsPackage.Handle(), "");
        return created ? created.Value().Handle() : ObjectHandle{};
    }

    ClothEditContext Context() noexcept {
        ClothEditContext context;
        context.registry = editor.Get();
        context.access = &access;
        context.mesh = mesh;
        context.package = package;
        context.names = &names;
        context.warnings = &warnings;
        context.bakePoses = bakePoses;
        return context;
    }

    // 메시 쓰기 Borrow를 쥔 채 fn(mesh)를 부른다(편집 명령과 같다).
    template <class Fn>
    auto Run(Fn&& fn) noexcept {
        using R = decltype(fn(*static_cast<SkeletalMesh*>(nullptr)));
        auto borrowed = editor->ResolveForWrite<SkeletalMesh>(access, mesh);
        if (!borrowed) {
            return R::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return R::Failure(value.Error());
        }

        return fn(*value.Value());
    }

    const SkeletalMesh* Mesh() noexcept {
        auto borrowed = editor->Resolve<SkeletalMesh>(access, mesh);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 에디터 패키지를 다시 쓴 byte다(bulk는 로드한 Package에서 — 실패하면 빈 배열).
    Array<uint8> Bytes() noexcept {
        asset_test::PackageBulkReader reader(*editor, packageHandle);
        PackageWriteOptions write = asset_test::EditorOptions();
        write.bulkSource = &reader;
        return asset_test::Write(allocator, *editor, packageHandle, write);
    }

    bool Valid() noexcept {
        const SkeletalMesh* value = Mesh();
        return value != nullptr && ValidateSkeletalMeshClothing(*value).IsOk() &&
               ValidateSkeletalMeshClothBindings(*value).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    Name Bone(uint32 index) noexcept {
        const SkeletalMesh* value = Mesh();
        return value != nullptr ? value->bones.bones[index].name : Name{};
    }

    Result<uint32> Create(uint32 lod, uint32 section, StringView name,
                          MeshDiagnostic* failure = nullptr, bool removeFromMesh = false,
                          int32 budget = 0, ObjectHandle physics = ObjectHandle{}) noexcept {
        ClothFromSectionSettings settings;
        settings.name = name;
        settings.removeFromMesh = removeFromMesh;
        settings.vertexBudget = budget;
        settings.physicsAsset = physics;
        const ClothEditContext context = Context();
        return Run([&](SkeletalMesh& value) noexcept {
            return CreateClothFromSection(value, context, lod, section, settings, failure);
        });
    }

    Result<uint32> CreateLod(uint32 lod, uint32 section, uint32 data, uint32 clothLod,
                             MeshDiagnostic* failure = nullptr, bool removeFromMesh = false,
                             bool remapMasks = false) noexcept {
        const ClothEditContext context = Context();
        ClothLodFromSectionSettings settings;
        settings.dataIndex = data;
        settings.clothLod = clothLod;
        settings.remapMasks = remapMasks;
        settings.removeFromMesh = removeFromMesh;
        return Run([&](SkeletalMesh& value) noexcept {
            return CreateClothLodFromSection(value, context, lod, section, settings, failure);
        });
    }

    Result<void> Rebuild(uint32 data, MeshDiagnostic* failure = nullptr) noexcept {
        const ClothEditContext context = Context();
        return Run([&](SkeletalMesh& value) noexcept {
            return RebuildClothMasks(value, context, data, failure);
        });
    }

    Result<void> Bind(uint32 lod, uint32 section, uint32 data, uint32 clothLod,
                      MeshDiagnostic* failure = nullptr) noexcept {
        const ClothEditContext context = Context();
        return Run([&](SkeletalMesh& value) noexcept {
            return BindCloth(value, context, lod, section, data, clothLod, failure);
        });
    }

    // 0번 천의 LOD lod에 마스크 둘을 둔다: MaxDistance(켬)와 이름 spare의 Drag(끔). 값은
    // SlopeMasks의 경사다.
    Result<void> PaintSlope(uint32 lod, Name spare) noexcept {
        return Run([&](SkeletalMesh& value) noexcept -> Result<void> {
            ClothingLod& target = value.clothing[0].lods[lod];
            ClothWeightMap extra(target.weightMaps.GetAllocator());
            extra.name = spare;
            extra.target = ClothWeightTarget::Drag;
            for (usize vertex = 0; vertex < target.simMesh.positions.Size(); ++vertex) {
                const Vec3& position = target.simMesh.positions[vertex];
                target.weightMaps[0].values[vertex] = position.x;
                if (auto added = extra.values.TryPushBack(position.y + 1.0f); !added) {
                    return added;
                }
            }

            if (auto added = target.weightMaps.TryPushBack(Move(extra)); !added) {
                return added;
            }

            if (auto pushed = PushClothWeightMaps(
                    target.weightMaps.View(), static_cast<uint32>(target.simMesh.positions.Size()),
                    target.simMesh.weightMaps);
                !pushed) {
                return pushed;
            }

            target.simMesh.fixedVertexCount =
                CountClothFixedVertices(target.simMesh.weightMaps.View());
            return Result<void>::Success();
        });
    }

    SystemAllocator backing;
    test::NFailAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    MemoryBulkSource bulk;
    Array<MeshDiagnostic> warnings;
    UniquePtr<ObjectRegistry> source;
    UniquePtr<ObjectRegistry> editor;
    RootRef<Package> sourcePackage;
    RootRef<Object> loadedRoot;
    RootRef<Package> physicsPackage;
    ObjectAccessContext access{};
    ObjectHandle packageHandle{};
    ObjectHandle mesh{};
    const Package* package = nullptr;
    // 있으면 섹션을 만들 때 LOD의 굽는 pose로 준다.
    const SkeletalMeshBakePoses* bakePoses = nullptr;
    bool ready = false;
};

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return !left.IsEmpty() && asset_test::SameBytes(left.View(), right.View());
}

bool Rejected(const MeshDiagnostic& failure, MeshIssue issue, uint32 index) noexcept {
    return failure.code == AssetDiagnosticCode::InvalidSetting &&
           failure.error == ErrorCode::InvalidArgument && failure.issue == issue &&
           failure.index == index;
}

// 칠한 map의 push 결과·고정 정점 수가 시뮬레이션 메시 값과 같은지다.
bool MasksInSync(const ClothingLod& lod, Allocator& allocator) noexcept {
    Array<ClothTargetWeights> expected(allocator);
    if (!PushClothWeightMaps(lod.weightMaps.View(),
                             static_cast<uint32>(lod.simMesh.positions.Size()), expected)) {
        return false;
    }

    const Array<ClothTargetWeights>& actual = lod.simMesh.weightMaps;
    if (actual.Size() != expected.Size() ||
        lod.simMesh.fixedVertexCount != CountClothFixedVertices(expected.View())) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index].target != expected[index].target ||
            actual[index].values.Size() != expected[index].values.Size()) {
            return false;
        }

        for (usize value = 0; value < actual[index].values.Size(); ++value) {
            if (actual[index].values[value] != expected[index].values[value]) {
                return false;
            }
        }
    }

    return true;
}

// EditScene::PaintSlope의 마스크 둘인지다. 값은 위치를 따른 경사라 어느 LOD로 옮겨도 정점 위치로
// 구할 수 있다.
bool SlopeMasks(const ClothingLod& lod, Name spare) noexcept {
    if (lod.weightMaps.Size() != 2) {
        return false;
    }

    const ClothWeightMap& reach = lod.weightMaps[0];
    const ClothWeightMap& drag = lod.weightMaps[1];
    const usize count = lod.simMesh.positions.Size();
    bool same = reach.name == Name{} && reach.enabled &&
                reach.target == ClothWeightTarget::MaxDistance && drag.name == spare &&
                !drag.enabled && drag.target == ClothWeightTarget::Drag &&
                reach.values.Size() == count && drag.values.Size() == count;
    for (usize vertex = 0; same && vertex < count; ++vertex) {
        const Vec3& position = lod.simMesh.positions[vertex];
        same = math::Abs(reach.values[vertex] - position.x) <= 1.0e-3f &&
               math::Abs(drag.values[vertex] - position.y - 1.0f) <= 1.0e-3f;
    }

    return same;
}

// 에디터 Registry에 있는 다른 스킨 메시다: 본 bones개(시험 메시와 같은 이름의 앞쪽), 원본 LOD 하나.
struct OtherMesh {
    OtherMesh(EditScene& scene, uint32 bones) noexcept {
        auto made = NewPackage(*scene.editor, scene.access, OtherAsset, PackageKind::Editor);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        auto created = scene.editor->NewObject<SkeletalMesh>(scene.access, TypeIdOf<SkeletalMesh>(),
                                                             package.Handle(), "");
        if (!created) {
            return;
        }

        mesh = created.Value().Handle();
        auto borrowed = scene.editor->ResolveForWrite<SkeletalMesh>(scene.access, mesh);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<SkeletalMesh*>::Failure(borrowed.Error());
        ready =
            value && (bones == 0 || ChainBones(scene.names, bones, value.Value()->bones)) &&
            value.Value()->sourceLods.TryPushBack(SkeletalMeshSourceLod(scene.allocator)).IsOk();
    }

    const SkeletalMesh* Value(EditScene& scene) const noexcept {
        auto borrowed = scene.editor->Resolve<SkeletalMesh>(scene.access, mesh);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<SkeletalMesh*>::Failure(borrowed.Error());
        return value ? value.Value() : nullptr;
    }

    RootRef<Package> package;
    ObjectHandle mesh{};
    bool ready = false;
};

// from의 천을 to에 복사한다(편집 명령처럼 쓰기 Borrow와 읽기 Borrow를 쥔다).
Result<uint32> CopyCloths(EditScene& scene, ObjectHandle to, ObjectHandle from,
                          MeshDiagnostic* failure = nullptr) noexcept {
    using CountResult = Result<uint32>;
    auto source = scene.editor->Resolve<SkeletalMesh>(scene.access, from);
    if (!source) {
        return CountResult::Failure(source.Error());
    }

    auto target = scene.editor->ResolveForWrite<SkeletalMesh>(scene.access, to);
    if (!target) {
        return CountResult::Failure(target.Error());
    }

    auto read = source.Value().Get();
    auto written = target.Value().Get();
    if (!read || !written) {
        return CountResult::Failure(!read ? read.Error() : written.Error());
    }

    ClothEditContext context = scene.Context();
    context.mesh = to;
    return CopyClothFrom(*written.Value(), context, *read.Value(), failure);
}

bool HasName(Span<const Name> names, Name name) noexcept {
    for (const Name value : names) {
        if (value == name) {
            return true;
        }
    }

    return false;
}

} // namespace

// 섹션에서 만들기: 이음매 용접(10 → 9), 고정밀 가중치(메시 설정 8비트여도 / 65535), 쓰는 본 셋,
// 새 LOD의 MaxDistance 마스크 하나·고정 정점 전부, lodMap = 원본 LOD 수 × ClothNoLod, 기준 본 0,
// physics asset 참조. 두 번째 천은 0번 천의 공유 설정을 복사하고 이름이 Cloth_1이다.
TEST(ClothingEditing_CreateFromSection) {
    EditScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle physics = scene.MakePhysicsAsset();
    REQUIRE(!physics.IsNull());
    auto created = scene.Create(0, 0, "Cloth", nullptr, false, 0, physics);
    REQUIRE(created);
    CHECK(created.Value() == 0 && scene.Valid() && scene.warnings.IsEmpty());
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 1);
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(cloth.name == scene.Intern("Cloth") && cloth.physicsAsset.Handle() == physics);
    CHECK(cloth.lods.Size() == 1 && cloth.lodMap.Size() == 2 && cloth.lodMap[0] == ClothNoLod &&
          cloth.lodMap[1] == ClothNoLod && cloth.referenceBoneIndex == 0);
    REQUIRE(cloth.usedBoneNames.Size() == 3 && cloth.usedBoneIndices.Size() == 3);
    CHECK(HasName(cloth.usedBoneNames.View(), scene.Bone(1)) &&
          HasName(cloth.usedBoneNames.View(), scene.Bone(2)) &&
          HasName(cloth.usedBoneNames.View(), scene.Bone(3)));
    for (usize index = 0; index < 3; ++index) {
        CHECK(scene.Bone(static_cast<uint32>(cloth.usedBoneIndices[index])) ==
              cloth.usedBoneNames[index]);
    }

    const ClothingLod& lod = cloth.lods[0];
    CHECK(lod.simMesh.positions.Size() == GridVertices && lod.simMesh.indices.Size() == 24 &&
          lod.simMesh.maxBoneWeights == 2);
    bool sawPair = false;
    for (const ClothVertexBones& bones : lod.simMesh.boneData) {
        if (bones.influenceCount == 2) {
            sawPair = true;
            CHECK(bones.boneWeights[0] == static_cast<float>(FirstWeight) / 65535.0f &&
                  bones.boneWeights[1] == static_cast<float>(SecondWeight) / 65535.0f);
        }
    }

    CHECK(sawPair);
    REQUIRE(lod.weightMaps.Size() == 1);
    CHECK(lod.weightMaps[0].name.IsNone() &&
          lod.weightMaps[0].target == ClothWeightTarget::MaxDistance && lod.weightMaps[0].enabled &&
          lod.weightMaps[0].values.Size() == GridVertices);
    CHECK(MasksInSync(lod, scene.allocator) &&
          lod.simMesh.fixedVertexCount == static_cast<int32>(GridVertices));

    // 공유 설정 복사와 이름 고유화.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].sharedConfig.iterationCount = 7;
        return Result<void>::Success();
    }));
    auto second = scene.Create(0, 1, "Cloth");
    REQUIRE(second);
    mesh = scene.Mesh();
    CHECK(second.Value() == 1 && mesh->clothing[1].name == scene.Intern("Cloth_1") &&
          mesh->clothing[1].sharedConfig.iterationCount == 7 &&
          mesh->clothing[1].physicsAsset.Handle().IsNull());
    CHECK(mesh->clothing[1].lods[0].simMesh.positions.Size() == 4 && scene.Valid());
}

// 이름 규칙: 잘못된 글자는 '_', 만들기는 자르지 않음, 빈 이름·None 거부, 가장 작은 빈 접미사.
// 이름 바꾸기는 자르고 자기 자신을 겹침에서 빼며, Cloth_3과 겹치면 Cloth_3_1이다.
TEST(ClothingEditing_Names) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Run(
        [&](SkeletalMesh& value) noexcept { return DeleteCloth(value, scene.Context(), 1); }));
    auto refilled = scene.Create(0, 0, "Cloth");
    REQUIRE(refilled);
    const SkeletalMesh* mesh = scene.Mesh();
    CHECK(mesh->clothing[0].name == scene.Intern("Cloth") &&
          mesh->clothing[1].name == scene.Intern("Cloth_2") &&
          mesh->clothing[2].name == scene.Intern("Cloth_1"));
    auto odd = scene.Create(0, 0, " My Cloth.v2 ");
    REQUIRE(odd);
    CHECK(scene.Mesh()->clothing[odd.Value()].name == scene.Intern("_My_Cloth_v2_"));
    for (const StringView bad : {StringView(""), StringView("None"), StringView("none")}) {
        MeshDiagnostic failure;
        CHECK(!scene.Create(0, 0, bad, &failure));
        CHECK(Rejected(failure, MeshIssue::ClothEditName, MeshNoIndex));
    }

    auto rename = [&](uint32 index, StringView name, MeshDiagnostic* failure = nullptr) {
        return scene.Run([&](SkeletalMesh& value) noexcept {
            return RenameCloth(value, scene.Context(), index, name, failure);
        });
    };

    REQUIRE(rename(1, "Cloth_3"));
    auto collided = rename(0, "Cloth_3");
    REQUIRE(collided);
    CHECK(collided.Value() == scene.Intern("Cloth_3_1"));
    auto self = rename(1, "  Cloth_3\t");
    REQUIRE(self);
    CHECK(self.Value() == scene.Intern("Cloth_3"));
    auto cleaned = rename(2, " a/b c ");
    REQUIRE(cleaned);
    CHECK(cleaned.Value() == scene.Intern("a_b_c"));
    for (const StringView bad : {StringView("   "), StringView(" None ")}) {
        MeshDiagnostic failure;
        CHECK(!rename(2, bad, &failure));
        CHECK(Rejected(failure, MeshIssue::ClothEditName, MeshNoIndex));
    }

    MeshDiagnostic range;
    CHECK(!rename(9, "X", &range));
    CHECK(Rejected(range, MeshIssue::ClothEditTarget, 9));
    CHECK(scene.Mesh()->clothing[2].name == scene.Intern("a_b_c") && scene.Valid());
}

// 예산 경고(성공 — index 정점 수, count 예산)와 baked 생성 LOD 추출(baked 높이).
TEST(ClothingEditing_BudgetAndBaked) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Under", nullptr, false, static_cast<int32>(GridVertices)));
    CHECK(scene.warnings.IsEmpty());
    REQUIRE(scene.Create(0, 0, "Over", nullptr, false, 5));
    REQUIRE(scene.warnings.Size() == 1);
    const MeshDiagnostic& warning = scene.warnings[0];
    CHECK(warning.code == AssetDiagnosticCode::None && warning.error == ErrorCode::None &&
          warning.issue == MeshIssue::ClothLodVertexBudget && warning.index == GridVertices &&
          warning.count == 5);
    auto baked = scene.Create(1, 0, "Baked");
    REQUIRE(baked);
    const ClothingData& cloth = scene.Mesh()->clothing[baked.Value()];
    for (const Vec3& position : cloth.lods[0].simMesh.positions) {
        CHECK(position.z == BakedHeight);
    }

    // baked 메시 첫 줄은 본 ba다.
    CHECK(HasName(cloth.usedBoneNames.View(), scene.Bone(0)) &&
          !HasName(cloth.usedBoneNames.View(), scene.Bone(1)) && scene.Valid());
}

// 앞 LOD를 줄여 만드는 LOD의 섹션도 줄인 모양에서 뽑는다.
TEST(ClothingEditing_CreateFromReducedLod) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Run([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& lod = value.sourceLods[1];
        lod.hasBakedSource = false;
        lod.bakedSource = MeshSourceData(scene.allocator);
        return Result<void>::Success();
    }));
    auto made = scene.Create(1, 0, "Reduced");
    REQUIRE(made);
    const ClothSimMesh& sim = scene.Mesh()->clothing[made.Value()].lods[0].simMesh;
    CHECK(sim.positions.Size() >= 3 && sim.positions.Size() < GridVertices);
    for (const Vec3& position : sim.positions) {
        CHECK(position.z == 0.0f);
    }

    CHECK(scene.Valid());
}

// 본을 빼며 pose를 굽는 LOD의 천은 구운 모양에서 뽑는다. pose를 받지 못하면 만들지 않는다. 굽지
// 않는 LOD에는 필요 없다.
TEST(ClothingEditing_CreateFromBakedPoseLod) {
    EditScene scene;
    REQUIRE(scene.ready);
    constexpr double Lift = 30.0;
    REQUIRE(scene.Run([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& lod = value.sourceLods[1];
        lod.hasBakedSource = false;
        lod.bakedSource = MeshSourceData(scene.allocator);
        lod.reduction.percentTriangles = 1.0f;
        lod.hasSource = false;
        lod.source = MeshSourceData(scene.allocator);
        CHECK(lod.bonesToRemove.TryPushBack(value.bones.bones[1].name) &&
              lod.bakePose.TryAssign(OtherAsset, ""));
        return Result<void>::Success();
    }));
    const Array<uint8> before = scene.Bytes();
    MeshDiagnostic failure;
    CHECK(!scene.Create(1, 0, "Missing", &failure));
    CHECK(Rejected(failure, MeshIssue::ClothEditBakePose, 1));
    CHECK(SameBytes(before, scene.Bytes()));
    REQUIRE(scene.Create(0, 0, "Full"));

    SkeletalMeshBakePoses poses(scene.allocator);
    Array<Transform> pose(scene.allocator);
    REQUIRE(pose.TryAppend(scene.Mesh()->bones.referencePose.View()));
    pose[1].translation.z += Lift;
    REQUIRE(poses.poses.TryPushBack(Move(pose)) &&
            poses.lods.TryPushBack(SkeletalMeshBakePoses::Lod{}) &&
            poses.lods.TryPushBack(SkeletalMeshBakePoses::Lod{.pose = 0}));
    // 다른 LOD만 읽은 값은 없는 것과 같다.
    scene.bakePoses = &poses;
    CHECK(!scene.Create(1, 0, "Unread", &failure));
    CHECK(Rejected(failure, MeshIssue::ClothEditBakePose, 1));
    poses.lods[1].read = true;
    auto made = scene.Create(1, 0, "Baked");
    REQUIRE(made);
    // 격자의 정점은 모두 뺀 본(b1과 그 자식)에 붙었다.
    const ClothSimMesh& sim = scene.Mesh()->clothing[made.Value()].lods[0].simMesh;
    CHECK(sim.positions.Size() == GridVertices);
    for (const Vec3& position : sim.positions) {
        CHECK(math::Abs(position.z - static_cast<float>(Lift)) <= 1.0e-3f);
    }

    CHECK(scene.warnings.IsEmpty());

    // 클립의 스켈레톤이 달라 굽지 않은 LOD는 원래 모양이고 경고한다. 실패하면 경고도 없다.
    poses.lods[1] = SkeletalMeshBakePoses::Lod{.mismatched = true, .read = true};
    CHECK(!scene.Create(1, 0, "None", &failure) && scene.warnings.IsEmpty());
    auto unbaked = scene.Create(1, 0, "Unbaked");
    REQUIRE(unbaked && scene.warnings.Size() == 1);
    const MeshDiagnostic& warning = scene.warnings[0];
    CHECK(warning.issue == MeshIssue::ClothEditBakePose && warning.index == 1 &&
          warning.code == AssetDiagnosticCode::SkeletonMismatch &&
          warning.error == ErrorCode::None);
    for (const Vec3& position : scene.Mesh()->clothing[unbaked.Value()].lods[0].simMesh.positions) {
        CHECK(position.z == 0.0f);
    }

    CHECK(scene.Valid());
}

// 섹션 disabled 켜기: 항목이 없으면 슬롯 대응(materialIndex −1) 항목을 정렬 자리에 넣고, LOD 0
// 항목이 있으면 그 사본(disabled만 참)을 넣고, (lod, section) 항목이 있으면 그 disabled만 켠다.
// 다른 항목은 그대로다.
TEST(ClothingEditing_RemoveFromMesh) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.lod = 0;
        entry.section = 1;
        entry.info.materialIndex = 1;
        entry.info.castShadow = false;
        return value.sectionInfo.TryPushBack(entry);
    }));
    REQUIRE(scene.Create(0, 0, "A", nullptr, true));
    REQUIRE(scene.Create(1, 1, "B", nullptr, true));
    const SkeletalMesh* mesh = scene.Mesh();
    REQUIRE(mesh->sectionInfo.Size() == 3);
    const MeshSectionInfoEntry& slot = mesh->sectionInfo[0];
    CHECK(slot.lod == 0 && slot.section == 0 && slot.info.materialIndex == -1 &&
          slot.info.disabled && slot.info.castShadow);
    const MeshSectionInfoEntry& kept = mesh->sectionInfo[1];
    CHECK(kept.lod == 0 && kept.section == 1 && kept.info.materialIndex == 1 &&
          !kept.info.disabled && !kept.info.castShadow);
    const MeshSectionInfoEntry& copied = mesh->sectionInfo[2];
    CHECK(copied.lod == 1 && copied.section == 1 && copied.info.materialIndex == 1 &&
          copied.info.disabled && !copied.info.castShadow);
    REQUIRE(scene.Create(0, 1, "C", nullptr, true));
    mesh = scene.Mesh();
    CHECK(mesh->sectionInfo.Size() == 3 && mesh->sectionInfo[1].info.disabled &&
          mesh->sectionInfo[1].info.materialIndex == 1);
    CHECK(!scene.Bytes().IsEmpty() && scene.Valid());
}

// LOD 만들기: 끝에 더하기(쓰는 본 이름 이어 붙이기, 바인딩·lodMap 그대로, 전환 자료 비움), 바꾸기
// (LOD 설정 유지·마스크 새로), 묶인 섹션·번호 밖 거부.
TEST(ClothingEditing_CreateLod) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Bind(0, 0, 0, 0));
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        ClothingLod& lod = value.clothing[0].lods[0];
        lod.useMultipleInfluences = true;
        lod.skinningKernelRadius = 33.0f;
        return lod.transitionUpSkinData.TryPushBack(ClothRenderMapping{});
    }));
    const usize namesBefore = scene.Mesh()->clothing[0].usedBoneNames.Size();
    auto appended = scene.CreateLod(1, 0, 0, 1);
    REQUIRE(appended);
    const SkeletalMesh* mesh = scene.Mesh();
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(appended.Value() == 1 && cloth.lods.Size() == 2 &&
          cloth.lods[1].simMesh.positions[0].z == BakedHeight);
    CHECK(cloth.usedBoneNames.Size() == namesBefore + 1 &&
          cloth.usedBoneNames[namesBefore] == scene.Bone(0) &&
          cloth.usedBoneIndices.Size() == namesBefore + 1);
    CHECK(cloth.lodMap[0] == 0 && cloth.lodMap[1] == ClothNoLod &&
          mesh->sourceLods[0].clothBindings.Size() == 1 &&
          mesh->sourceLods[1].clothBindings.IsEmpty());
    CHECK(cloth.lods[0].transitionUpSkinData.IsEmpty() && scene.Valid());

    // 바꾸기: 섹션 1(사각형)으로 천 LOD 0을 다시 만든다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        ClothingLod& lod = value.clothing[0].lods[0];
        lod.weightMaps[0].enabled = false;
        ClothWeightMap extra(lod.weightMaps.GetAllocator());
        return lod.weightMaps.TryPushBack(Move(extra));
    }));
    auto replaced = scene.CreateLod(0, 1, 0, 0);
    REQUIRE(replaced);
    mesh = scene.Mesh();
    const ClothingLod& lod = mesh->clothing[0].lods[0];
    CHECK(replaced.Value() == 0 && lod.simMesh.positions.Size() == 4 && lod.useMultipleInfluences &&
          lod.skinningKernelRadius == 33.0f);
    CHECK(lod.weightMaps.Size() == 1 && lod.weightMaps[0].enabled &&
          lod.weightMaps[0].target == ClothWeightTarget::MaxDistance &&
          MasksInSync(lod, scene.allocator));
    CHECK(mesh->clothing[0].lodMap[0] == 0 && mesh->sourceLods[0].clothBindings.Size() == 1 &&
          scene.Valid());

    MeshDiagnostic bound;
    CHECK(!scene.CreateLod(0, 0, 0, 1, &bound));
    CHECK(Rejected(bound, MeshIssue::ClothEditSection, 0));
    MeshDiagnostic far;
    CHECK(!scene.CreateLod(0, 1, 0, 3, &far));
    CHECK(Rejected(far, MeshIssue::ClothEditTarget, 3));
    MeshDiagnostic data;
    CHECK(!scene.CreateLod(0, 1, 4, 0, &data));
    CHECK(Rejected(data, MeshIssue::ClothEditTarget, 4));

    // 섹션을 그리지 않게 하며 끝에 더한다(메시 LOD 1 섹션 1 → 천 LOD 2).
    auto removed = scene.CreateLod(1, 1, 0, 2, nullptr, true);
    REQUIRE(removed);
    mesh = scene.Mesh();
    bool disabled = false;
    for (const MeshSectionInfoEntry& entry : mesh->sectionInfo) {
        disabled = disabled || (entry.lod == 1 && entry.section == 1 && entry.info.disabled);
    }

    CHECK(removed.Value() == 2 && mesh->clothing[0].lods.Size() == 3 && disabled && scene.Valid());
}

// 마스크를 옮기며 LOD 만들기: 끝에 더하기는 앞 LOD, LOD 0 바꾸기는 옛 LOD 0에서 이름·대상·켬과 값을
// 옮긴다. 시뮬레이션 map과 고정 정점 수도 맞는다. 원본에 마스크가 없으면 새 LOD에도 없다.
TEST(ClothingEditing_CreateLodRemapsMasks) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    const Name spare = scene.Intern("Spare");
    REQUIRE(scene.PaintSlope(0, spare));

    // LOD 1의 섹션 0은 같은 격자가 법선 방향으로 떨어져 있다.
    REQUIRE(scene.CreateLod(1, 0, 0, 1, nullptr, false, true));
    const ClothingData* cloth = &scene.Mesh()->clothing[0];
    REQUIRE(cloth->lods.Size() == 2);
    CHECK(SlopeMasks(cloth->lods[1], spare) && MasksInSync(cloth->lods[1], scene.allocator));
    CHECK(cloth->lods[1].simMesh.fixedVertexCount == 3 && scene.Valid());

    // 섹션 1은 x 100의 사각형이다. 원본 밖이라 값이 경사를 따라 커진다(자르지 않는다).
    REQUIRE(scene.CreateLod(0, 1, 0, 0, nullptr, false, true));
    cloth = &scene.Mesh()->clothing[0];
    CHECK(cloth->lods[0].simMesh.positions.Size() == 4);
    CHECK(SlopeMasks(cloth->lods[0], spare) && MasksInSync(cloth->lods[0], scene.allocator));
    CHECK(scene.Valid());

    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        ClothingLod& lod = value.clothing[0].lods[1];
        lod.weightMaps.Clear();
        lod.simMesh.weightMaps.Clear();
        lod.simMesh.fixedVertexCount = 0;
        return Result<void>::Success();
    }));
    REQUIRE(scene.CreateLod(0, 1, 0, 2, nullptr, false, true));
    cloth = &scene.Mesh()->clothing[0];
    CHECK(cloth->lods[2].weightMaps.IsEmpty() && cloth->lods[2].simMesh.weightMaps.IsEmpty() &&
          scene.Valid());

    // 원본 LOD에 삼각형이 없으면 실패하고 그대로다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[2].simMesh.indices.Clear();
        return Result<void>::Success();
    }));
    const Array<uint8> before = scene.Bytes();
    MeshDiagnostic failure;
    CHECK(!scene.CreateLod(0, 1, 0, 3, &failure, true, true));
    CHECK(Rejected(failure, MeshIssue::ClothEditRemap, 2) && SameBytes(before, scene.Bytes()));

    // 원본 마스크의 값 수가 정점 수와 다르면(많아도) 실패다.
    REQUIRE(scene.PaintSlope(0, spare));
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        return value.clothing[0].lods[0].weightMaps[1].values.TryPushBack(1.0f);
    }));
    MeshDiagnostic extra;
    CHECK(!scene.CreateLod(0, 1, 0, 1, &extra, false, true));
    CHECK(Rejected(extra, MeshIssue::ClothEditRemap, 0));
}

// LOD 0의 마스크가 아래 LOD로 차례로 옮겨지고 옛 마스크는 사라진다. LOD가 하나거나 옮길 수 없으면
// 모든 LOD가 그대로다. 어느 할당이 실패해도 그대로다.
TEST(ClothingEditing_RebuildMasks) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    MeshDiagnostic failure;
    CHECK(!scene.Rebuild(0, &failure));
    CHECK(Rejected(failure, MeshIssue::ClothEditTarget, 0));
    MeshDiagnostic range;
    CHECK(!scene.Rebuild(1, &range));
    CHECK(Rejected(range, MeshIssue::ClothEditTarget, 1));

    const Name spare = scene.Intern("Spare");
    REQUIRE(scene.PaintSlope(0, spare));
    REQUIRE(scene.CreateLod(1, 0, 0, 1));
    REQUIRE(scene.CreateLod(0, 1, 0, 2));
    const Array<uint8> before = scene.Bytes();
    bool done = false;
    uint64 attempt = 1;
    for (; !done && attempt < 1000; ++attempt) {
        MeshDiagnostic memory;
        scene.allocator.FailOnAttempt(attempt);
        const Result<void> rebuilt = scene.Rebuild(0, &memory);
        scene.allocator.DisableFailure();
        done = rebuilt.IsOk();
        if (!done) {
            CHECK(rebuilt.Error() == ErrorCode::OutOfMemory && memory.issue == MeshIssue::None);
            CHECK(SameBytes(before, scene.Bytes()));
        }
    }

    REQUIRE(done && attempt > 5);
    const ClothingData& cloth = scene.Mesh()->clothing[0];
    for (const ClothingLod& lod : cloth.lods) {
        CHECK(SlopeMasks(lod, spare) && MasksInSync(lod, scene.allocator));
    }

    CHECK(scene.Valid());

    // 가운데 LOD를 원본으로 쓸 수 없으면 앞 LOD도 바꾸지 않는다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].weightMaps[1].values[0] = 9.0f;
        value.clothing[0].lods[1].simMesh.indices.Clear();
        return Result<void>::Success();
    }));
    const Array<uint8> broken = scene.Bytes();
    MeshDiagnostic middle;
    CHECK(!scene.Rebuild(0, &middle));
    CHECK(Rejected(middle, MeshIssue::ClothEditRemap, 1) && SameBytes(broken, scene.Bytes()));
}

// 묶기: lodMap·바인딩·기준 본(가장 깊은 공통 조상), UE 순서의 거부(천 LOD가 다른·같은 메시 LOD에
// 이미 매핑, 메시 LOD가 다른 천 LOD), 묶인 섹션·다각형 묶음 수 밖·번호 밖. 풀기는 lodMap 칸을
// 비운다.
TEST(ClothingEditing_BindUnbind) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Bind(0, 0, 0, 0));
    const SkeletalMesh* mesh = scene.Mesh();
    CHECK(mesh->clothing[0].lodMap[0] == 0 && mesh->clothing[0].referenceBoneIndex == 1);
    REQUIRE(mesh->sourceLods[0].clothBindings.Size() == 1);
    const SkeletalMeshClothBinding& binding = mesh->sourceLods[0].clothBindings[0];
    CHECK(binding.section == 0 && binding.dataIndex == 0 && binding.clothLod == 0 && scene.Valid());
    REQUIRE(scene.CreateLod(1, 0, 0, 1));

    struct Case {
        uint32 lod;
        uint32 section;
        uint32 data;
        uint32 clothLod;
        MeshIssue issue;
        uint32 index;
    };

    const Case cases[] = {
        {1, 1, 0, 0, MeshIssue::ClothEditBind, 1},    // 천 LOD 0이 메시 LOD 0에 이미 매핑
        {0, 1, 0, 0, MeshIssue::ClothEditBind, 0},    // 같은 메시 LOD에 이미 매핑
        {0, 1, 0, 1, MeshIssue::ClothEditBind, 0},    // lodMap[0]이 다른 천 LOD
        {0, 0, 0, 1, MeshIssue::ClothEditSection, 0}, // 섹션이 이미 묶임
        {0, 2, 0, 1, MeshIssue::ClothEditSection, 2}, // 다각형 묶음 수 밖
        {3, 0, 0, 1, MeshIssue::ClothEditSection, 0}, // 메시 LOD 밖
        {1, 1, 0, 5, MeshIssue::ClothEditBind, 1},    // 천 LOD 밖(UE Error_NoClothingLod)
        {1, 1, 9, 0, MeshIssue::ClothEditTarget, 9},  // 천 밖
    };
    const Array<uint8> before = scene.Bytes();
    for (const Case& value : cases) {
        MeshDiagnostic failure;
        CHECK(!scene.Bind(value.lod, value.section, value.data, value.clothLod, &failure));
        CHECK(Rejected(failure, value.issue, value.index));
    }

    CHECK(SameBytes(before, scene.Bytes()));
    REQUIRE(scene.Bind(1, 0, 0, 1));
    mesh = scene.Mesh();
    // 두 LOD의 가중 본(bb·bc·bd와 ba·bc·bd)의 공통 조상은 ba다.
    CHECK(mesh->clothing[0].lodMap[1] == 1 && mesh->clothing[0].referenceBoneIndex == 0 &&
          scene.Valid());

    auto unbind = [&](uint32 lod, uint32 section, MeshDiagnostic* failure = nullptr) {
        return scene.Run([&](SkeletalMesh& value) noexcept {
            return UnbindCloth(value, scene.Context(), lod, section, failure);
        });
    };

    auto removed = unbind(0, 0);
    REQUIRE(removed);
    CHECK(removed.Value() && scene.Mesh()->clothing[0].lodMap[0] == ClothNoLod &&
          scene.Mesh()->sourceLods[0].clothBindings.IsEmpty() && scene.Valid());
    auto again = unbind(0, 0);
    REQUIRE(again);
    CHECK(!again.Value());
    MeshDiagnostic range;
    CHECK(!unbind(2, 0, &range));
    CHECK(Rejected(range, MeshIssue::ClothEditSection, 0));
    // 풀린 섹션에 다른 천 LOD를 묶을 수 있다.
    REQUIRE(scene.Run([&](SkeletalMesh& value) noexcept {
        return UnbindCloth(value, scene.Context(), 1, 0).IsOk()
                   ? BindCloth(value, scene.Context(), 0, 1, 0, 1)
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }));
    CHECK(scene.Mesh()->sourceLods[0].clothBindings[0].section == 1 && scene.Valid());
}

// 천 지우기(뒤 천 dataIndex 당김)·마지막 LOD 지우기(lodMap·바인딩·전환 자료 정리, LOD 하나뿐이면
// 거부).
TEST(ClothingEditing_DeleteClothAndLod) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "A"));
    REQUIRE(scene.CreateLod(1, 0, 0, 1));
    REQUIRE(scene.Bind(0, 0, 0, 0));
    REQUIRE(scene.Bind(1, 0, 0, 1));
    REQUIRE(scene.Create(0, 1, "B"));
    REQUIRE(scene.Bind(0, 1, 1, 0));
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        return value.clothing[0].lods[0].transitionDownSkinData.TryPushBack(ClothRenderMapping{});
    }));
    REQUIRE(scene.Run([&](SkeletalMesh& value) noexcept {
        return DeleteLastClothLod(value, scene.Context(), 0);
    }));
    const SkeletalMesh* mesh = scene.Mesh();
    CHECK(mesh->clothing[0].lods.Size() == 1 && mesh->clothing[0].lodMap[1] == ClothNoLod &&
          mesh->sourceLods[1].clothBindings.IsEmpty() &&
          mesh->sourceLods[0].clothBindings.Size() == 2 &&
          mesh->clothing[0].lods[0].transitionDownSkinData.IsEmpty() && scene.Valid());
    MeshDiagnostic single;
    CHECK(!scene.Run([&](SkeletalMesh& value) noexcept {
        return DeleteLastClothLod(value, scene.Context(), 0, &single);
    }));
    CHECK(Rejected(single, MeshIssue::ClothEditTarget, 0));

    REQUIRE(scene.Run(
        [&](SkeletalMesh& value) noexcept { return DeleteCloth(value, scene.Context(), 0); }));
    mesh = scene.Mesh();
    REQUIRE(mesh->clothing.Size() == 1 && mesh->sourceLods[0].clothBindings.Size() == 1);
    const SkeletalMeshClothBinding& binding = mesh->sourceLods[0].clothBindings[0];
    CHECK(mesh->clothing[0].name == scene.Intern("B") && binding.section == 1 &&
          binding.dataIndex == 0 && binding.clothLod == 0 && scene.Valid());
    MeshDiagnostic range;
    CHECK(!scene.Run([&](SkeletalMesh& value) noexcept {
        return DeleteCloth(value, scene.Context(), 1, &range);
    }));
    CHECK(Rejected(range, MeshIssue::ClothEditTarget, 1));
}

// 마스크: 더하기("New Mask"·None·끔·0)·대상·켜기(같은 대상 다른 마스크 끔)·복사·이름 바꾸기·지우기.
// 연산마다 시뮬레이션 메시 map·고정 정점 수가 마스크와 맞는다. 대상 None 마스크 켜기는 거부다.
TEST(ClothingEditing_Masks) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    auto edit = [&](auto&& fn) {
        return scene.Run([&](SkeletalMesh& value) noexcept { return fn(value, scene.Context()); });
    };

    auto lod = [&]() -> const ClothingLod& { return scene.Mesh()->clothing[0].lods[0]; };
    auto added = edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return AddClothMask(value, context, 0, 0);
    });
    REQUIRE(added);
    CHECK(added.Value() == 1);
    {
        const ClothWeightMap& map = lod().weightMaps[1];
        CHECK(map.name == scene.Intern("New Mask") && map.target == ClothWeightTarget::None &&
              !map.enabled && map.values.Size() == GridVertices && map.values[0] == 0.0f);
        CHECK(MasksInSync(lod(), scene.allocator));
    }

    MeshDiagnostic none;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskEnabled(value, context, 0, 0, 1, true, &none);
    }));
    CHECK(Rejected(none, MeshIssue::ClothEditTarget, 1));

    // 마스크 1을 MaxDistance 7로 칠하고 켜면 마스크 0이 꺼진다(고정 정점 0).
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        Array<float>& values = value.clothing[0].lods[0].weightMaps[1].values;
        for (float& item : values) {
            item = 7.0f;
        }

        return SetClothMaskTarget(value, context, 0, 0, 1, ClothWeightTarget::MaxDistance);
    }));
    CHECK(MasksInSync(lod(), scene.allocator) && lod().simMesh.fixedVertexCount == 9);
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskEnabled(value, context, 0, 0, 1, true);
    }));
    CHECK(!lod().weightMaps[0].enabled && lod().weightMaps[1].enabled &&
          MasksInSync(lod(), scene.allocator) && lod().simMesh.fixedVertexCount == 0);

    // 마스크 0(0 값)을 1에 복사하면 다시 모두 고정이다.
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return CopyClothMask(value, context, 0, 0, 0, 1);
    }));
    CHECK(lod().weightMaps[1].values[3] == 0.0f && MasksInSync(lod(), scene.allocator) &&
          lod().simMesh.fixedVertexCount == 9);

    // 값을 통째로 바꾸면 시뮬레이션 map과 고정 정점 수가 따라온다(정점 둘만 0).
    float painted[GridVertices];
    for (float& item : painted) {
        item = 3.0f;
    }

    painted[2] = 0.0f;
    painted[5] = 0.0f;
    REQUIRE(edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskValues(value, context, 0, 0, 1, Span<const float>(painted));
    }));
    CHECK(lod().weightMaps[1].values[3] == 3.0f && MasksInSync(lod(), scene.allocator) &&
          lod().simMesh.fixedVertexCount == 2);
    // 길이가 다르거나 유한하지 않거나 번호가 밖이면 그대로다.
    MeshDiagnostic length;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskValues(value, context, 0, 0, 1,
                                  Span<const float>(painted, GridVertices - 1), &length);
    }));
    CHECK(Rejected(length, MeshIssue::ClothEditVertexCount, GridVertices - 1));
    MeshDiagnostic outside;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskValues(value, context, 0, 0, 2, Span<const float>(painted), &outside);
    }));
    CHECK(Rejected(outside, MeshIssue::ClothEditTarget, 2));
    painted[4] = platform::BitCast<float>(0x7f800000u);
    MeshDiagnostic infinite;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskValues(value, context, 0, 0, 1, Span<const float>(painted), &infinite);
    }));
    CHECK(Rejected(infinite, MeshIssue::ClothNonFinite, 4));
    CHECK(lod().weightMaps[1].values[4] == 3.0f && lod().simMesh.fixedVertexCount == 2);

    // 대상을 None으로 바꾸면 꺼진다(켜진 map이 없어 고정 0).
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskTarget(value, context, 0, 0, 1, ClothWeightTarget::None);
    }));
    CHECK(!lod().weightMaps[1].enabled && MasksInSync(lod(), scene.allocator) &&
          lod().simMesh.weightMaps.IsEmpty() && lod().simMesh.fixedVertexCount == 0);

    MeshDiagnostic empty;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return RenameClothMask(value, context, 0, 0, 1, "", &empty);
    }));
    CHECK(Rejected(empty, MeshIssue::ClothEditName, 1));
    MeshDiagnostic noneName;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return RenameClothMask(value, context, 0, 0, 1, "none", &noneName);
    }));
    CHECK(Rejected(noneName, MeshIssue::ClothEditName, 1));
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return RenameClothMask(value, context, 0, 0, 1, " Edge ");
    }));
    CHECK(lod().weightMaps[1].name == scene.Intern(" Edge "));

    // 켜진 마스크 0을 다시 켜고 지우면 시뮬레이션 map이 빈다.
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskEnabled(value, context, 0, 0, 0, true);
    }));
    CHECK(lod().simMesh.fixedVertexCount == 9);
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return DeleteClothMask(value, context, 0, 0, 0);
    }));
    CHECK(lod().weightMaps.Size() == 1 && lod().weightMaps[0].name == scene.Intern(" Edge ") &&
          MasksInSync(lod(), scene.allocator) && lod().simMesh.fixedVertexCount == 0);

    MeshDiagnostic range;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return DeleteClothMask(value, context, 0, 0, 4, &range);
    }));
    CHECK(Rejected(range, MeshIssue::ClothEditTarget, 4));
    MeshDiagnostic lodRange;
    CHECK(!edit([&](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return AddClothMask(value, context, 0, 2, &lodRange);
    }));
    CHECK(Rejected(lodRange, MeshIssue::ClothEditTarget, 2));
    CHECK(scene.Valid());
}

// 시뮬레이션 정점 색을 마스크로 옮긴다: 새 천은 원본에 색이 없어 흰색, 채널 넷과 배율, 값과 고정
// 정점 수. 색이 없는 LOD·유한하지 않은 값·번호 밖·할당 실패는 메시를 바꾸지 않는다.
TEST(ClothingEditing_CopyMaskFromVertexColor) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    const auto copy = [&scene](uint32 clothLod, uint32 mask, ClothColorChannel channel, float scale,
                               MeshDiagnostic* failure = nullptr) noexcept {
        return scene.Run([&](SkeletalMesh& value) noexcept {
            return CopyClothMaskFromVertexColor(value, scene.Context(), 0, clothLod, mask, channel,
                                                scale, failure);
        });
    };
    const auto lod = [&scene]() noexcept -> const ClothingLod& {
        return scene.Mesh()->clothing[0].lods[0];
    };
    REQUIRE(lod().simMesh.colors.Size() == GridVertices);
    for (const Color& color : lod().simMesh.colors) {
        CHECK(color == Color::White());
    }

    // 색은 에디터 패키지에 저장된다.
    const Array<uint8> white = scene.Bytes();
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        for (Color& color : value.clothing[0].lods[0].simMesh.colors) {
            color = Color(255, 51, 0, 102);
        }

        value.clothing[0].lods[0].simMesh.colors[3] = Color(0, 255, 51, 0);
        return Result<void>::Success();
    }));
    CHECK(!SameBytes(white, scene.Bytes()) && scene.Valid());

    struct Case {
        ClothColorChannel channel;
        float scale;
        float most;
        float third;
        int32 fixedVertices;
    };

    const Case cases[] = {
        {ClothColorChannel::Red, 100.0f, 100.0f, 0.0f, 1},
        {ClothColorChannel::Green, 10.0f, 2.0f, 10.0f, 0},
        {ClothColorChannel::Blue, 1.0f, 0.0f, 0.2f, static_cast<int32>(GridVertices) - 1},
        {ClothColorChannel::Alpha, 5.0f, 2.0f, 0.0f, 1},
    };
    for (const Case& value : cases) {
        REQUIRE(copy(0, 0, value.channel, value.scale));
        REQUIRE(lod().weightMaps[0].values.Size() == GridVertices);
        for (usize vertex = 0; vertex < GridVertices; ++vertex) {
            const float expected = vertex == 3 ? value.third : value.most;
            CHECK(math::Abs(lod().weightMaps[0].values[vertex] - expected) <= 1.0e-5f);
        }

        CHECK(MasksInSync(lod(), scene.allocator));
        CHECK(lod().simMesh.fixedVertexCount == value.fixedVertices);
    }

    const Array<uint8> before = scene.Bytes();
    // 이미 그 값이면 비워 둔 시뮬레이션 map(교환으로 들어온 천)도 건드리지 않는다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].simMesh.weightMaps.Clear();
        return Result<void>::Success();
    }));
    REQUIRE(copy(0, 0, ClothColorChannel::Alpha, 5.0f));
    CHECK(lod().simMesh.weightMaps.IsEmpty());
    REQUIRE(copy(0, 0, ClothColorChannel::Red, 1.0f));
    REQUIRE(copy(0, 0, ClothColorChannel::Alpha, 5.0f));
    CHECK(SameBytes(before, scene.Bytes()));
    MeshDiagnostic infinite;
    CHECK(!copy(0, 0, ClothColorChannel::Red, platform::BitCast<float>(0x7f800000u), &infinite));
    CHECK(Rejected(infinite, MeshIssue::ClothNonFinite, 0));
    MeshDiagnostic mask;
    CHECK(!copy(0, 1, ClothColorChannel::Red, 1.0f, &mask));
    CHECK(Rejected(mask, MeshIssue::ClothEditTarget, 1));
    MeshDiagnostic range;
    CHECK(!copy(1, 0, ClothColorChannel::Red, 1.0f, &range));
    CHECK(Rejected(range, MeshIssue::ClothEditTarget, 1));
    CHECK(SameBytes(before, scene.Bytes()));
    bool done = false;
    uint64 attempt = 1;
    for (; !done && attempt < 100; ++attempt) {
        scene.allocator.FailOnAttempt(attempt);
        const Result<void> copied = copy(0, 0, ClothColorChannel::Red, 3.0f);
        scene.allocator.DisableFailure();
        done = copied.IsOk();
        if (!done) {
            CHECK(copied.Error() == ErrorCode::OutOfMemory);
            CHECK(SameBytes(before, scene.Bytes()));
        }
    }

    CHECK(done && attempt > 2);

    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].lods[0].simMesh.colors.Clear();
        return Result<void>::Success();
    }));
    const Array<uint8> colorless = scene.Bytes();
    MeshDiagnostic none;
    CHECK(!copy(0, 0, ClothColorChannel::Red, 1.0f, &none));
    CHECK(Rejected(none, MeshIssue::ClothEditVertexCount, 0));
    CHECK(SameBytes(colorless, scene.Bytes()) && scene.Valid());
}

// 다른 메시의 천을 모두 복사한다: 마스크·정점 색·physics asset, 새 lodMap, 본은 이름으로 다시 찾고
// 없는 본은 루트와 경고, 이름이 겹치면 번호, 공유 설정은 받는 메시의 것.
TEST(ClothingEditing_CopyClothFrom) {
    EditScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle physics = scene.MakePhysicsAsset();
    REQUIRE(!physics.IsNull());
    REQUIRE(scene.Create(0, 0, "Cloth", nullptr, false, 0, physics));
    REQUIRE(scene.Create(0, 1, "Belt"));
    REQUIRE(scene.Bind(0, 0, 0, 0));
    const Name spare = scene.Intern("Spare");
    REQUIRE(scene.PaintSlope(0, spare));
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        Array<Color>& colors = value.clothing[0].lods[0].simMesh.colors;
        for (usize vertex = 0; vertex < colors.Size(); ++vertex) {
            colors[vertex] = Color(static_cast<uint8>(vertex * 20), 7, 200, 90);
        }

        value.clothing[0].sharedConfig.iterationCount = 3;
        value.clothing[1].sharedConfig.iterationCount = 3;
        return Result<void>::Success();
    }));
    OtherMesh other(scene, 2);
    REQUIRE(other.ready);
    const Array<uint8> before = scene.Bytes();
    auto copied = CopyCloths(scene, other.mesh, scene.mesh);
    REQUIRE(copied.IsOk());
    CHECK(copied.Value() == 2u);
    CHECK(SameBytes(before, scene.Bytes()));
    const SkeletalMesh* mesh = other.Value(scene);
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 2);
    CHECK(ValidateSkeletalMeshClothing(*mesh).IsOk());
    const ClothingData& cloth = mesh->clothing[0];
    CHECK(cloth.name == scene.Intern("Cloth") && mesh->clothing[1].name == scene.Intern("Belt"));
    CHECK(cloth.physicsAsset.Handle() == physics);
    CHECK(mesh->clothing[1].physicsAsset.Handle().IsNull());
    CHECK(cloth.sharedConfig.iterationCount == 3);
    CHECK(cloth.lodMap.Size() == 1 && cloth.lodMap[0] == ClothNoLod);
    CHECK(cloth.referenceBoneIndex == 0 && mesh->sourceLods[0].clothBindings.IsEmpty());
    REQUIRE(cloth.lods.Size() == 1);
    CHECK(SlopeMasks(cloth.lods[0], spare) && MasksInSync(cloth.lods[0], scene.allocator));
    const Array<Color>& colors = cloth.lods[0].simMesh.colors;
    REQUIRE(colors.Size() == GridVertices);
    for (usize vertex = 0; vertex < colors.Size(); ++vertex) {
        CHECK(colors[vertex] == Color(static_cast<uint8>(vertex * 20), 7, 200, 90));
    }

    // 받는 메시의 본은 ba·bb다. bc·bd는 루트로 간다.
    REQUIRE(cloth.usedBoneNames.Size() == 3 && cloth.usedBoneIndices.Size() == 3);
    for (usize bone = 0; bone < 3; ++bone) {
        CHECK(cloth.usedBoneIndices[bone] ==
              (cloth.usedBoneNames[bone] == mesh->bones.bones[1].name ? 1 : 0));
    }

    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].issue == MeshIssue::ClothEditBone && scene.warnings[0].index == 0 &&
          scene.warnings[0].count == 2 && scene.warnings[0].code == AssetDiagnosticCode::None);

    // 다시 복사하면 이름에 번호가 붙고, 공유 설정은 받는 메시 0번 천의 것이다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.clothing[0].sharedConfig.iterationCount = 5;
        value.clothing[1].sharedConfig.iterationCount = 5;
        return Result<void>::Success();
    }));
    REQUIRE(CopyCloths(scene, other.mesh, scene.mesh));
    mesh = other.Value(scene);
    REQUIRE(mesh != nullptr && mesh->clothing.Size() == 4);
    CHECK(ValidateSkeletalMeshClothing(*mesh).IsOk());
    CHECK(mesh->clothing[2].name == scene.Intern("Cloth_1") &&
          mesh->clothing[3].name == scene.Intern("Belt_1"));
    CHECK(mesh->clothing[2].sharedConfig.iterationCount == 3 &&
          mesh->clothing[3].sharedConfig.iterationCount == 3);
    CHECK(scene.warnings.Size() == 2 && scene.warnings[1].index == 2);
}

// 복사할 수 없으면 메시와 경고가 그대로다: 같은 메시, 본이 없는 메시, 할당 실패마다. 원본에 천이
// 없으면 0이다.
TEST(ClothingEditing_CopyClothFromFailures) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Create(0, 1, "Belt"));
    MeshDiagnostic same;
    CHECK(!scene.Run([&](SkeletalMesh& value) noexcept {
        return CopyClothFrom(value, scene.Context(), value, &same);
    }));
    CHECK(Rejected(same, MeshIssue::ClothEditTarget, MeshNoIndex));

    OtherMesh other(scene, 2);
    REQUIRE(other.ready);
    const Array<uint8> clean = scene.Bytes();
    auto none = CopyCloths(scene, scene.mesh, other.mesh);
    REQUIRE(none.IsOk());
    CHECK(none.Value() == 0u);
    CHECK(SameBytes(clean, scene.Bytes()));

    REQUIRE(CopyCloths(scene, other.mesh, scene.mesh));
    scene.warnings.Clear();
    bool done = false;
    uint64 attempt = 1;
    for (; !done && attempt < 400; ++attempt) {
        scene.allocator.FailOnAttempt(attempt);
        const Result<uint32> copied = CopyCloths(scene, scene.mesh, other.mesh);
        scene.allocator.DisableFailure();
        done = copied.IsOk();
        if (!done) {
            CHECK(copied.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.warnings.IsEmpty());
            CHECK(SameBytes(clean, scene.Bytes()));
        }
    }

    CHECK(done && attempt > 2 && scene.Valid());
    CHECK(scene.Mesh()->clothing.Size() == 4 && scene.warnings.IsEmpty());

    // 본이 없는 메시는 천을 받을 수 없다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.bones.bones.Clear();
        value.bones.referencePose.Clear();
        return Result<void>::Success();
    }));
    MeshDiagnostic boneless;
    CHECK(!CopyCloths(scene, scene.mesh, other.mesh, &boneless));
    CHECK(Rejected(boneless, MeshIssue::InvalidBoneHierarchy, 0));
    CHECK(scene.Mesh()->clothing.Size() == 4);
}

// 실패하면 메시 바이트(에디터 패키지 직렬화)가 그대로다: 이름·섹션·묶인 섹션·LOD·원본 없는 LOD·
// 문맥 누락·원소를 더한 뒤 실패.
TEST(ClothingEditing_FailuresKeepMesh) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    REQUIRE(scene.Bind(0, 0, 0, 0));
    const Array<uint8> before = scene.Bytes();
    REQUIRE(!before.IsEmpty());
    MeshDiagnostic name;
    CHECK(!scene.Create(0, 1, "None", &name, true, 1));
    CHECK(Rejected(name, MeshIssue::ClothEditName, MeshNoIndex) && scene.warnings.IsEmpty());
    MeshDiagnostic section;
    CHECK(!scene.Create(0, 2, "X", &section, true));
    CHECK(Rejected(section, MeshIssue::ClothEditSection, 2));
    MeshDiagnostic lod;
    CHECK(!scene.Create(2, 0, "X", &lod));
    CHECK(Rejected(lod, MeshIssue::ClothEditSection, 0));
    MeshDiagnostic boundLod;
    CHECK(!scene.CreateLod(0, 0, 0, 1, &boundLod, true));
    CHECK(Rejected(boundLod, MeshIssue::ClothEditSection, 0));
    // 이미 묶인 섹션에서 새 천을 만들지 않는다(UE HasClothingData).
    MeshDiagnostic bound;
    CHECK(!scene.Create(0, 0, "X", &bound, true));
    CHECK(Rejected(bound, MeshIssue::ClothEditSection, 0));
    // 원소를 더한 뒤 실패(physics asset 자리에 PhysicsAsset이 아닌 객체)는 원소를 지워 되돌린다.
    CHECK(!scene.Create(0, 1, "X", nullptr, true, 1, scene.mesh));
    CHECK(scene.warnings.IsEmpty());
    MeshDiagnostic missing;
    CHECK(!scene.Run([&](SkeletalMesh& value) noexcept {
        ClothEditContext context = scene.Context();
        context.package = nullptr;
        const ClothFromSectionSettings settings;
        return CreateClothFromSection(value, context, 0, 1, settings, &missing);
    }));
    CHECK(missing.code == AssetDiagnosticCode::InvalidSetting && missing.issue == MeshIssue::None);
    CHECK(SameBytes(before, scene.Bytes()) && scene.Valid());

    // 만들 것이 없는 LOD(원본도 baked도 없고, 줄일 LOD 0에도 원본이 없다)는 거부한다.
    REQUIRE(scene.Run([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        value.sourceLods[1].hasSource = false;
        value.sourceLods[1].hasBakedSource = false;
        return Result<void>::Success();
    }));
    MeshDiagnostic noSource;
    CHECK(!scene.Create(1, 0, "X", &noSource));
    CHECK(Rejected(noSource, MeshIssue::ClothEditSection, 0));
    MeshDiagnostic noSourceBind;
    CHECK(!scene.Bind(1, 0, 0, 0, &noSourceBind));
    CHECK(Rejected(noSourceBind, MeshIssue::ClothEditSection, 0));
    CHECK(scene.Mesh()->clothing.Size() == 1);
}

// 마스크 다시 넣기가 실패하면(켜진 마스크 값 수가 틀림) 바꾼 대상·켬이 되돌아간다.
TEST(ClothingEditing_MaskPushFailureRestores) {
    EditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create(0, 0, "Cloth"));
    auto edit = [&](auto&& fn) {
        return scene.Run([&](SkeletalMesh& value) noexcept { return fn(value, scene.Context()); });
    };

    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return AddClothMask(value, context, 0, 0);
    }));
    REQUIRE(edit([](SkeletalMesh& value, const ClothEditContext&) noexcept {
        (void)value.clothing[0].lods[0].weightMaps[0].values.TryPopBack();
        return Result<void>::Success();
    }));
    CHECK(!edit([](SkeletalMesh& value, const ClothEditContext& context) noexcept {
        return SetClothMaskTarget(value, context, 0, 0, 1, ClothWeightTarget::MaxDistance);
    }));
    const ClothingLod* lod = &scene.Mesh()->clothing[0].lods[0];
    CHECK(lod->weightMaps[1].target == ClothWeightTarget::None && !lod->weightMaps[1].enabled &&
          lod->weightMaps[0].enabled &&
          lod->weightMaps[0].target == ClothWeightTarget::MaxDistance);
}

} // namespace clothing_editing_tests_file
