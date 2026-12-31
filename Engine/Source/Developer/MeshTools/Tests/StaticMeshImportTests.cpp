#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/StaticMeshImport.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>

// 정적 메시 임포트 서비스 시험이다(Docs/Design/MeshAnimationAssets 5.5.3절): 필드
// 채우기(원본·baked· 볼록 bulk가 출력 bulk 번호로 옮겨짐 — 번호를 일부러 어긋나게 둔다,
// 슬롯·참조·섹션 정보·소켓·플랫폼 값, renderData 비움), 새 임포트는 옛 값을 남기지 않음, 재임포트는
// 사용자 편집 보존(슬롯 머티리얼· 편집기 소켓·설정, replaceSettingsOnReimport), 검증 실패의
// 코드·detail·순서(저장 전 실패라 bulk를 넘기지 않음), bulk 원본 Load의 ref 판정.
using namespace rocks;
namespace static_mesh_import_tests_file {

namespace {

// 출력 bulk 번호를 서비스 내부 번호와 어긋나게 하는 앞 entry 수다.
constexpr uint32 DummyBulkEntries = 7;

constexpr AssetId MaterialAsset{Guid{0x4d41540000000000ull, 1}};
constexpr AssetId SecondMaterialAsset{Guid{0x4d41540000000000ull, 2}};
constexpr AssetId CollisionAsset{Guid{0x434f4c0000000000ull, 3}};
constexpr AssetId HeightAsset{Guid{0x5445580000000000ull, 4}};

// 가짜 임포트 문맥이다(출력은 미리 만든 메시, bulk는 메모리, OpenAsset은 표).
class FakeContext final : public AssetImportContext {
public:
    FakeContext(ObjectRegistry& registry, ObjectHandle output, Allocator& allocator,
                bool reimport = false) noexcept
        : bulk(allocator), registry_(registry), access_(registry.OwnerAccess()), output_(output),
          reimport_(reimport) {
        for (uint32 index = 0; index < DummyBulkEntries; ++index) {
            const uint8 filler = static_cast<uint8>(index);
            dummyAdded = bulk.AddCopy(Span<const uint8>(&filler, 1)).IsOk() && dummyAdded;
        }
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

    bool IsExistingOutput(ObjectHandle) const noexcept override {
        return reimport_ && !newOutput;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView, TypeId) noexcept override {
        return Result<ObjectHandle>::Success(output_);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle target, Array<uint8>&& raw) noexcept override {
        if (target != output_) {
            return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
        }

        ++addedBulks;
        return bulk.Add(Move(raw));
    }

    // 앞 경고 몇 개를 남긴다(시험이 코드·detail을 본다).
    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (warningCount < MaxRecordedWarnings) {
            warningCodes[warningCount] = code;
            warningDetails[warningCount] = detail;
        }

        ++warningCount;
        return Result<void>::Success();
    }

    // 첫 진단만 남긴다(서비스는 실패마다 Fail을 한 번 부른다 — 두 번째는 결함).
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

    // 표에 없는 id는 실제 문맥처럼 MissingDependency 진단을 남기고 NotFound다.
    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        for (usize index = 0; index < count; ++index) {
            if (ids[index] == asset) {
                return Result<ObjectHandle>::Success(handles[index]);
            }
        }

        (void)Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return {};
    }

    void Add(AssetId id, ObjectHandle handle) noexcept {
        ids[count] = id;
        handles[count] = handle;
        ++count;
    }

    MemoryBulkSource bulk;
    bool dummyAdded = true;
    uint32 addedBulks = 0;
    uint32 failCount = 0;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;
    static constexpr uint32 MaxRecordedWarnings = 4;
    uint32 warningCount = 0;
    // 재임포트에서 처음 생긴 출력인 척한다(IsExistingOutput이 거짓).
    bool newOutput = false;
    AssetDiagnosticCode warningCodes[MaxRecordedWarnings] = {};
    uint64 warningDetails[MaxRecordedWarnings] = {};
    AssetId ids[4];
    ObjectHandle handles[4];
    usize count = 0;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle output_;
    bool reimport_;
};

struct ImportScene {
    ImportScene() noexcept : types(allocator), registration(types, allocator), names(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4d455349ull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        ready = ready && registry.Get() != nullptr && Make<StaticMesh>(mesh, meshRoot) &&
                Make<StaticMesh>(other, otherRoot) && Make<Material>(material, materialRoot) &&
                Make<Material>(second, secondRoot) && Make<Texture2D>(height, heightRoot);
    }

    ~ImportScene() noexcept {
        meshRoot.Reset();
        otherRoot.Reset();
        materialRoot.Reset();
        secondRoot.Reset();
        heightRoot.Reset();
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

    StaticMesh* Mesh() noexcept {
        auto borrowed = registry->ResolveForWrite<StaticMesh>(registry->OwnerAccess(), mesh);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    void AddReferences(FakeContext& context) noexcept {
        context.Add(MaterialAsset, material);
        context.Add(SecondMaterialAsset, second);
        context.Add(CollisionAsset, other);
        context.Add(HeightAsset, height);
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
    ObjectHandle mesh{};
    ObjectHandle other{};
    ObjectHandle material{};
    ObjectHandle second{};
    ObjectHandle height{};
    RootRef<StaticMesh> meshRoot;
    RootRef<StaticMesh> otherRoot;
    RootRef<Material> materialRoot;
    RootRef<Material> secondRoot;
    RootRef<Texture2D> heightRoot;
    bool ready = false;
};

// 정육면체 볼록 형상(점 8개, index 없음)이다.
ConvexGeometry Cube(Allocator& allocator) noexcept {
    ConvexGeometry geometry(allocator);
    for (uint32 corner = 0; corner < 8; ++corner) {
        CHECK(geometry.vertices.TryPushBack(Vec3d((corner & 1) != 0 ? 5.0 : -5.0,
                                                  (corner & 2) != 0 ? 5.0 : -5.0,
                                                  (corner & 4) != 0 ? 5.0 : -5.0)));
    }

    return geometry;
}

// 단일 LOD 명세다.
StaticMeshImportSpec Basic(const StaticMeshImportLod& lod) noexcept {
    StaticMeshImportSpec spec;
    spec.lods = Span<const StaticMeshImportLod>(&lod, 1);
    return spec;
}

// Interchange 임포트 시험의 reader다: UV 없는 사각형(첫 빈 라이트맵 채널 1).
Result<void> ReadQuadWithoutUv(Span<const AssetImportSource>,
                               mesh_import::InterchangeMesh& mesh) noexcept {
    return mesh_source_test::BuildQuad(mesh.source) ? Result<void>::Success()
                                                    : Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace

// 필드 채우기와 bulk 왕복: 원본·baked·볼록 bulk가 출력 번호로 옮겨지고(앞 entry로 번호를 어긋나게
// 해도 출력 bulk에서 Load가 같은 메시), 슬롯·참조·섹션 정보·소켓·충돌·플랫폼 값이 채워지고
// renderData는 빈다.
TEST(StaticMeshImport_FillsFields) {
    ImportScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator);
    REQUIRE(context.dummyAdded);
    scene.AddReferences(context);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    MeshSource shared(scene.allocator);
    REQUIRE(mesh_source_test::BuildSharedMesh(shared));
    const StaticMeshImportFloat screens[1] = {{"Android", 0.25f}};
    StaticMeshImportLod lods[2];
    lods[0].source = &quad;
    lods[0].screenSize = 1.0f;
    lods[0].screenSizePerPlatform = Span<const StaticMeshImportFloat>(screens);
    lods[1].bakedSource = &shared;
    lods[1].reduction.percentTriangles = 0.5f;
    StaticMeshImportSlot slot;
    slot.slotName = "Body";
    slot.importedSlotName = "Body_Imported";
    slot.material = MaterialAsset;
    MeshSectionInfoEntry entry;
    entry.lod = 1;
    entry.section = 0;
    entry.info.castShadow = false;
    StaticMeshImportSocket socket;
    socket.name = "Muzzle";
    socket.tag = "barrel";
    SimpleCollision collision(scene.allocator);
    CollisionSphere sphere;
    sphere.radius = 3.0f;
    REQUIRE(collision.spheres.TryPushBack(sphere));
    REQUIRE(collision.convexes.TryPushBack(CollisionConvex{}));
    const ConvexGeometry convexes[1] = {Cube(scene.allocator)};
    const StaticMeshImportInt minLods[1] = {{"Android", 1}};
    StaticMeshImportSpec spec;
    spec.lods = Span<const StaticMeshImportLod>(lods);
    spec.slots = Span<const StaticMeshImportSlot>(&slot, 1);
    spec.sectionInfo = Span<const MeshSectionInfoEntry>(&entry, 1);
    spec.sockets = Span<const StaticMeshImportSocket>(&socket, 1);
    spec.collision = &collision;
    spec.convexes = Span<const ConvexGeometry>(convexes);
    spec.complexCollisionMesh = CollisionAsset;
    spec.lodGroup = "SmallProp";
    spec.minLodPerPlatform = Span<const StaticMeshImportInt>(minLods);
    spec.lightMapResolution = 32;
    // 기본 충돌 값(개정 26 — 사본으로 옮긴다).
    BodyCollisionDefaults defaults(scene.allocator);
    REQUIRE(defaults.profileName.TryAssign("Custom"));
    defaults.objectType = CollisionChannel::Pawn;
    defaults.collisionEnabled = CollisionEnabled::QueryOnly;
    ChannelResponse response(scene.allocator);
    REQUIRE(response.channel.TryAssign("Camera"));
    response.response = CollisionResponse::Ignore;
    REQUIRE(defaults.customResponses.TryPushBack(Move(response)));
    spec.defaultCollision = &defaults;
    MeshDiagnostic meshFailure;
    REQUIRE(ImportStaticMesh(context, scene.mesh, spec, &meshFailure));
    CHECK(meshFailure.code == AssetDiagnosticCode::None && context.failCount == 0);
    StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->sourceLods.Size() == 2);
    const Name android = scene.Intern("android");
    CHECK(mesh->sourceLods[0].hasSource && !mesh->sourceLods[0].hasBakedSource &&
          mesh->sourceLods[0].screenSize.Resolve(android) == 0.25f &&
          mesh->sourceLods[0].screenSize.defaultValue == 1.0f);
    CHECK(!mesh->sourceLods[1].hasSource && mesh->sourceLods[1].hasBakedSource &&
          IsStaticMeshLodGenerated(mesh->sourceLods[1]));
    CHECK(mesh->sourceLods[0].source.topology.bulkId >= DummyBulkEntries);
    MeshSource readSource(scene.allocator);
    REQUIRE(readSource.Load(mesh->sourceLods[0].source, context.bulk, scene.names));
    CHECK(mesh_source_test::SameMesh(quad, readSource));
    MeshSource readBaked(scene.allocator);
    REQUIRE(readBaked.Load(mesh->sourceLods[1].bakedSource, context.bulk, scene.names));
    CHECK(mesh_source_test::SameMesh(shared, readBaked));
    REQUIRE(mesh->materialSlots.Size() == 1);
    CHECK(mesh->materialSlots[0].material.Handle() == scene.material &&
          mesh->materialSlots[0].overlayMaterial.Handle() == ObjectHandle{} &&
          mesh->materialSlots[0].slotName == scene.Intern("Body") &&
          mesh->materialSlots[0].importedSlotName == scene.Intern("Body_Imported"));
    CHECK(mesh->complexCollisionMesh.Handle() == scene.other);
    CHECK(mesh->sectionInfo.Size() == 1 && !mesh->sectionInfo[0].info.castShadow);
    REQUIRE(mesh->sockets.Size() == 1);
    CHECK(mesh->sockets[0].tag.View() == StringView("barrel") && mesh->sockets[0].createdAtImport);
    REQUIRE(mesh->simpleCollision.convexes.Size() == 1);
    const CollisionConvex& convex = mesh->simpleCollision.convexes[0];
    CHECK(convex.vertices.bulkId >= DummyBulkEntries);
    auto points = context.bulk.ReadBulk(convex.vertices);
    REQUIRE(points);
    CHECK(points.Value().Size() == 8 * sizeof(Vec3d) &&
          mesh->simpleCollision.spheres[0].radius == 3.0f);
    CHECK(mesh->minLod.Resolve(android) == 1 && mesh->lightMapResolution == 32 &&
          mesh->renderData.lods.IsEmpty() && mesh->lodGroup == scene.Intern("SmallProp"));
    REQUIRE(mesh->defaultCollision.customResponses.Size() == 1);
    CHECK(mesh->defaultCollision.profileName.View() == "Custom" &&
          mesh->defaultCollision.objectType == CollisionChannel::Pawn &&
          mesh->defaultCollision.collisionEnabled == CollisionEnabled::QueryOnly &&
          mesh->defaultCollision.customResponses[0].channel.View() == "Camera" &&
          mesh->defaultCollision.customResponses[0].response == CollisionResponse::Ignore &&
          mesh->defaultCollision.profileName.View().Data() != defaults.profileName.View().Data());
}

// 새 임포트(재임포트 아님)는 옛 슬롯·소켓·참조·설정을 남기지 않고 renderData를 비운다.
TEST(StaticMeshImport_NewImportReplaces) {
    ImportScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator);
    scene.AddReferences(context);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    StaticMeshImportLod lod;
    lod.source = &quad;
    StaticMeshImportSlot slots[2];
    slots[0].material = MaterialAsset;
    StaticMeshImportSocket socket;
    StaticMeshImportSpec spec = Basic(lod);
    spec.slots = Span<const StaticMeshImportSlot>(slots);
    spec.sockets = Span<const StaticMeshImportSocket>(&socket, 1);
    spec.complexCollisionMesh = CollisionAsset;
    spec.lightMapResolution = 8;
    spec.lodGroup = "SmallProp";
    REQUIRE(ImportStaticMesh(context, scene.mesh, spec));
    REQUIRE(scene.Mesh() != nullptr);
    CHECK(scene.Mesh()->materialSlots.Size() == 2 && scene.Mesh()->sockets.Size() == 1);
    scene.Mesh()->renderData.sphereRadius = 5.0;
    REQUIRE(scene.Mesh()->defaultCollision.profileName.TryAssign("Custom"));
    REQUIRE(ImportStaticMesh(context, scene.mesh, Basic(lod)));
    StaticMesh* mesh = scene.Mesh();
    CHECK(mesh->materialSlots.Size() == 0 && mesh->sockets.IsEmpty() &&
          mesh->sourceLods.Size() == 1);
    CHECK(mesh->complexCollisionMesh.Handle() == ObjectHandle{} &&
          mesh->lightMapResolution == StaticMeshDefaultLightMapResolution &&
          mesh->renderData.sphereRadius == 0.0 && mesh->lodGroup.IsNone());
    // 명세 기본 충돌 값이 null이면 기본값이다.
    CHECK(mesh->defaultCollision.profileName.IsEmpty());
}

// 메시를 미는 높이 그림: 슬롯 차례를 지키고(빈 슬롯도 남긴다), 재임포트는 옛 값을 두며
// replaceSettingsOnReimport면 명세 값이다. 다른 타입의 참조와 유한하지 않은 값은 거절한다.
TEST(StaticMeshImport_DisplacementMaps) {
    ImportScene scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    StaticMeshImportLod lod;
    lod.source = &quad;
    StaticMeshImportDisplacementMap maps[2];
    maps[1].texture = HeightAsset;
    maps[1].magnitude = 4.0f;
    maps[1].center = 0.5f;
    StaticMeshImportSpec spec = Basic(lod);
    spec.displacementMaps = Span<const StaticMeshImportDisplacementMap>(maps);
    const auto import = [&](FakeContext& context, const StaticMeshImportSpec& value) noexcept {
        scene.AddReferences(context);
        return ImportStaticMesh(context, scene.mesh, value).IsOk();
    };
    const auto matches = [&]() noexcept {
        const StaticMesh* mesh = scene.Mesh();
        return mesh != nullptr && mesh->displacementMaps.Size() == 2 &&
               mesh->displacementMaps[0].texture.Handle().IsNull() &&
               mesh->displacementMaps[1].texture.Handle() == scene.height &&
               mesh->displacementMaps[1].magnitude == 4.0f &&
               mesh->displacementMaps[1].center == 0.5f;
    };
    FakeContext first(*scene.registry, scene.mesh, scene.allocator);
    REQUIRE(import(first, spec));
    CHECK(matches());

    FakeContext kept(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(import(kept, Basic(lod)));
    CHECK(matches());
    StaticMeshImportSpec replace = Basic(lod);
    replace.replaceSettingsOnReimport = true;
    FakeContext replaced(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(import(replaced, replace));
    REQUIRE(scene.Mesh() != nullptr);
    CHECK(scene.Mesh()->displacementMaps.IsEmpty());

    // 슬롯이 없으므로 참조의 자리는 충돌 메시 0, 거리장 메시 1, 그 뒤 높이 그림이다.
    maps[1].texture = MaterialAsset;
    FakeContext wrong(*scene.registry, scene.mesh, scene.allocator);
    CHECK(!import(wrong, spec));
    CHECK(wrong.failCode == AssetDiagnosticCode::TypeMismatch && wrong.failDetail == 3 &&
          wrong.failCount == 1 && wrong.addedBulks == 0);
    maps[1].texture = HeightAsset;
    maps[1].center = mesh_source_test::TestInfinity();
    FakeContext infinite(*scene.registry, scene.mesh, scene.allocator);
    CHECK(!import(infinite, spec));
    CHECK(infinite.failCode == AssetDiagnosticCode::InvalidSetting && infinite.failDetail == 1);
}

// 라이트맵 설정 제약(원본 경로 — Docs/Design/Ignis 14.7.3절): UV 속성 없는 원본은 1채널, 생성 켬
// (dst 1)이라 채널 2 → 좌표 번호 5는 1, 해상도 0은 4로 고치고 바뀐 필드마다 경고(detail = 필드).
// 명세가 제약을 끄면(교환 경로) 값을 그대로 둔다.
TEST(StaticMeshImport_LightmapRestrictions) {
    ImportScene scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    StaticMeshImportLod lod;
    lod.source = &quad;
    StaticMeshImportSpec spec = Basic(lod);
    spec.lightMapResolution = 0;
    spec.lightMapCoordinateIndex = 5;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator);
        REQUIRE(ImportStaticMesh(context, scene.mesh, spec));
        const StaticMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        CHECK(mesh->lightMapResolution == StaticMeshMinLightMapResolution);
        CHECK(mesh->lightMapCoordinateIndex == 1);
        REQUIRE(context.warningCount == 2);
        CHECK(context.warningCodes[0] == AssetDiagnosticCode::LightmapSettingAdjusted);
        CHECK(context.warningDetails[0] ==
              static_cast<uint64>(StaticMeshLightmapField::LightMapResolution));
        CHECK(context.warningCodes[1] == AssetDiagnosticCode::LightmapSettingAdjusted);
        CHECK(context.warningDetails[1] ==
              static_cast<uint64>(StaticMeshLightmapField::LightMapCoordinateIndex));
    }

    spec.enforceLightmapRestrictions = false;
    FakeContext untouched(*scene.registry, scene.mesh, scene.allocator);
    REQUIRE(ImportStaticMesh(untouched, scene.mesh, spec));
    CHECK(scene.Mesh()->lightMapResolution == 0 && scene.Mesh()->lightMapCoordinateIndex == 5);
    CHECK(untouched.warningCount == 0);
}

// Interchange 임포트(Docs/Design/Ignis 14.7.3절, UE InterchangeStaticMeshFactory.cpp:1022–1033):
// 새 임포트는 라이트맵 결과 채널(dstLightmapIndex)과 좌표 번호를 첫 빈 채널(UV 없는 사각형 → 1)로
// 두고 해상도는 기본값이다. 재임포트는 사용자가 바꾼 옛 값을 유지한다(제약 안이라 경고도 없다).
TEST(StaticMeshImport_InterchangeLightmapDefaults) {
    ImportScene scene;
    REQUIRE(scene.ready);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator);
        REQUIRE(mesh_import::ImportInterchange(context, TypeIdOf<StaticMesh>(), ReadQuadWithoutUv));
        CHECK(context.warningCount == 0);
    }

    StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->sourceLods.Size() == 1);
    CHECK(mesh->sourceLods[0].build.dstLightmapIndex == 1 && mesh->lightMapCoordinateIndex == 1);
    CHECK(mesh->lightMapResolution == StaticMeshDefaultLightMapResolution);

    mesh->sourceLods[0].build.dstLightmapIndex = 2;
    mesh->lightMapCoordinateIndex = 2;
    mesh->lightMapResolution = 128;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
        REQUIRE(mesh_import::ImportInterchange(context, TypeIdOf<StaticMesh>(), ReadQuadWithoutUv));
        CHECK(context.warningCount == 0);
    }

    mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->sourceLods[0].build.dstLightmapIndex == 2 && mesh->lightMapCoordinateIndex == 2 &&
          mesh->lightMapResolution == 128);
}

// 재임포트: importedSlotName이 같은 옛 슬롯의 이름·머티리얼, 편집기 소켓, 설정을 보존한다.
// replaceSettingsOnReimport면 명세가 준 머티리얼과 설정이 이긴다.
TEST(StaticMeshImport_ReimportPreservesEdits) {
    ImportScene scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    StaticMeshImportLod lod;
    lod.source = &quad;
    StaticMeshImportSlot slot;
    slot.slotName = "Body";
    slot.importedSlotName = "Body_Imported";
    slot.material = MaterialAsset;
    StaticMeshImportSocket socket;
    socket.name = "Imported";
    MeshSectionInfoEntry entry;
    entry.info.castShadow = false;
    StaticMeshImportSpec spec = Basic(lod);
    spec.slots = Span<const StaticMeshImportSlot>(&slot, 1);
    spec.sockets = Span<const StaticMeshImportSocket>(&socket, 1);
    spec.sectionInfo = Span<const MeshSectionInfoEntry>(&entry, 1);
    spec.distanceFieldSelfShadowBias = 5.0f;
    spec.supportUniformlyDistributedSampling = true;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator);
        scene.AddReferences(context);
        REQUIRE(ImportStaticMesh(context, scene.mesh, spec));
    }

    // 사용자 편집: 슬롯 이름, 편집기 소켓, 설정. 쿠킹 결과도 남아 있다고 둔다.
    StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->distanceFieldSelfShadowBias == 5.0f && mesh->supportUniformlyDistributedSampling);
    mesh->distanceFieldSelfShadowBias = 7.0f;
    mesh->materialSlots[0].slotName = scene.Intern("Renamed");
    MeshSocket editor(scene.allocator);
    editor.name = scene.Intern("Editor");
    REQUIRE(mesh->sockets.TryPushBack(Move(editor)));
    mesh->lightMapResolution = 128;
    REQUIRE(mesh->defaultCollision.profileName.TryAssign("OverlapAll"));
    mesh->sourceLods[0].build.useFullPrecisionUVs = true;
    mesh->renderData.sphereRadius = 5.0;

    StaticMeshImportSlot reslot;
    reslot.importedSlotName = "Body_Imported";
    StaticMeshImportSocket resocket;
    resocket.name = "Imported2";
    StaticMeshImportSpec again = Basic(lod);
    BodyCollisionDefaults blockAll(scene.allocator);
    REQUIRE(blockAll.profileName.TryAssign("BlockAll"));
    again.defaultCollision = &blockAll;
    again.slots = Span<const StaticMeshImportSlot>(&reslot, 1);
    again.sockets = Span<const StaticMeshImportSocket>(&resocket, 1);
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportStaticMesh(context, scene.mesh, again));
    }

    mesh = scene.Mesh();
    REQUIRE(mesh->materialSlots.Size() == 1 && mesh->sockets.Size() == 2);
    CHECK(mesh->materialSlots[0].material.Handle() == scene.material &&
          mesh->materialSlots[0].slotName == scene.Intern("Renamed"));
    CHECK(mesh->sockets[0].name == scene.Intern("Imported2") &&
          mesh->sockets[1].name == scene.Intern("Editor") && !mesh->sockets[1].createdAtImport);
    // 설정은 재임포트가 보존한다(명세 again은 플래그 거짓).
    CHECK(mesh->distanceFieldSelfShadowBias == 7.0f && mesh->supportUniformlyDistributedSampling);
    CHECK(mesh->lightMapResolution == 128 && mesh->sourceLods[0].build.useFullPrecisionUVs &&
          mesh->defaultCollision.profileName.View() == "OverlapAll");
    // 명세 섹션 정보가 비면 옛 값을 유지하고, renderData는 비운다.
    CHECK(mesh->sectionInfo.Size() == 1 && !mesh->sectionInfo[0].info.castShadow &&
          mesh->renderData.sphereRadius == 0.0);

    // replaceSettingsOnReimport는 머티리얼과 설정을 명세 값으로 바꾼다.
    reslot.material = SecondMaterialAsset;
    again.replaceSettingsOnReimport = true;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
        scene.AddReferences(context);
        REQUIRE(ImportStaticMesh(context, scene.mesh, again));
    }

    mesh = scene.Mesh();
    CHECK(mesh->materialSlots[0].material.Handle() == scene.second &&
          mesh->materialSlots[0].slotName == scene.Intern("Renamed"));
    CHECK(mesh->lightMapResolution == StaticMeshDefaultLightMapResolution &&
          mesh->distanceFieldSelfShadowBias == 0.0f && !mesh->supportUniformlyDistributedSampling &&
          !mesh->sourceLods[0].build.useFullPrecisionUVs &&
          mesh->defaultCollision.profileName.View() == "BlockAll");
}

namespace {

// 재임포트가 남길 것을 보는 메시다: 파일 LOD 둘(슬롯 A·B), 따로 넣은 LOD 2, LOD 1과 LOD 2를
// 기준으로 하는 생성 LOD 3·4, 사용자가 더한 슬롯 Extra, 사용자 단순 충돌, LOD 1·3의 섹션 정보.
constexpr uint32 AddedLodMarker = 77;

struct KeepScene : ImportScene {
    KeepScene() noexcept : quad(allocator), shared(allocator) {
        ready = ready && mesh_source_test::BuildQuad(quad) &&
                mesh_source_test::BuildSharedMesh(shared) && ImportFirst() && Edit();
    }

    bool ImportFirst() noexcept {
        StaticMeshImportLod lods[2];
        lods[0].source = &quad;
        lods[1].source = &shared;
        StaticMeshImportSlot slots[2];
        slots[0].slotName = slots[0].importedSlotName = "A";
        slots[1].slotName = slots[1].importedSlotName = "B";
        slots[0].material = MaterialAsset;
        StaticMeshImportSpec spec;
        spec.lods = Span<const StaticMeshImportLod>(lods);
        spec.slots = Span<const StaticMeshImportSlot>(slots);
        FakeContext context(*registry, mesh, allocator);
        AddReferences(context);
        return ImportStaticMesh(context, mesh, spec).IsOk();
    }

    bool Edit() noexcept {
        StaticMesh* value = Mesh();
        if (value == nullptr) {
            return false;
        }

        const ObjectAccessContext access = registry->OwnerAccess();
        // 원소를 더하고 참조를 바꾸는 동안 owner의 Borrow를 쥔다(ObjectRegistry 계약).
        auto held = registry->ResolveForWrite<StaticMesh>(access, mesh);
        if (!held) {
            return false;
        }

        auto extra = registry->AddElement(access, mesh, value->materialSlots);
        if (!extra) {
            return false;
        }

        value->materialSlots[extra.Value()].slotName = Intern("Extra");
        value->materialSlots[extra.Value()].importedSlotName = Intern("Extra");
        bool edited = registry
                          ->SetElementReference(access, mesh, value->materialSlots, 0,
                                                value->materialSlots[0].material, second)
                          .IsOk();
        StaticMeshSourceLod added(allocator);
        added.hasSource = true;
        added.source.vertexCount = AddedLodMarker;
        edited = edited && added.importFile.path.TryAssign("Meshes/Rock_LOD2.glb").IsOk() &&
                 value->sourceLods.TryPushBack(Move(added)).IsOk();
        const int32 bases[] = {1, 2};
        for (const int32 base : bases) {
            StaticMeshSourceLod generated(allocator);
            generated.reduction.baseLod = base;
            edited = edited && value->sourceLods.TryPushBack(Move(generated)).IsOk();
        }

        value->lodForCollision = 2;
        MeshSectionInfoEntry first;
        first.lod = 1;
        first.info.materialIndex = 1;
        MeshSectionInfoEntry generated;
        generated.lod = 3;
        generated.info.materialIndex = 2;
        CollisionSphere sphere;
        sphere.radius = 4.0f;
        return edited && value->sectionInfo.TryPushBack(first).IsOk() &&
               value->sectionInfo.TryPushBack(generated).IsOk() &&
               value->simpleCollision.spheres.TryPushBack(sphere).IsOk();
    }

    // 슬롯이 B·A 차례인 LOD lodCount개 파일로 재임포트한다.
    bool Reimport(FakeContext& context, usize lodCount, bool replace) noexcept {
        StaticMeshImportLod lods[3];
        for (StaticMeshImportLod& lod : lods) {
            lod.source = &quad;
        }

        StaticMeshImportSlot slots[2];
        slots[0].slotName = slots[0].importedSlotName = "B";
        slots[1].slotName = slots[1].importedSlotName = "A";
        slots[0].material = MaterialAsset;
        slots[1].material = MaterialAsset;
        StaticMeshImportSpec spec;
        spec.lods = Span<const StaticMeshImportLod>(lods, lodCount);
        spec.slots = Span<const StaticMeshImportSlot>(slots);
        spec.replaceSettingsOnReimport = replace;
        AddReferences(context);
        return ImportStaticMesh(context, mesh, spec).IsOk();
    }

    MeshSource quad;
    MeshSource shared;
};

} // namespace

// 재임포트는 파일 LOD 뒤의 따로 넣은 LOD와 생성 LOD를 남긴다(Docs/Design/MeshEditor 10장 MXD19):
// 앞으로 당기고 축소 기준 LOD·섹션 정보의 LOD와 슬롯 번호를 고치며, 쓰는 슬롯을 뒤에 붙인다.
// 사용자가 넣은 머티리얼과 단순 충돌도 남고, 파일에서 사라진 파일 LOD(LOD 1)는 지운다.
TEST(StaticMeshImport_ReimportKeepsAddedLods) {
    KeepScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Mesh()->sourceLods[1].importedWithBase);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(scene.Reimport(context, 1, false));
    CHECK(context.warningCount == 0);
    const StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 4);
    CHECK(mesh->sourceLods[0].importedWithBase && mesh->sourceLods[0].source.vertexCount == 4);
    CHECK(!mesh->sourceLods[1].importedWithBase &&
          mesh->sourceLods[1].source.vertexCount == AddedLodMarker &&
          mesh->sourceLods[1].importFile.path.View() == "Meshes/Rock_LOD2.glb");
    // LOD 1이 사라졌으므로 기준 LOD는 0, 당겨진 LOD 2는 1이다.
    CHECK(!mesh->sourceLods[2].hasSource && mesh->sourceLods[2].reduction.baseLod == 0 &&
          mesh->sourceLods[3].reduction.baseLod == 1);
    REQUIRE(mesh->materialSlots.Size() == 3);
    CHECK(mesh->materialSlots[0].slotName == scene.Intern("B") &&
          mesh->materialSlots[0].material.Handle() == scene.material &&
          mesh->materialSlots[1].slotName == scene.Intern("A") &&
          mesh->materialSlots[1].material.Handle() == scene.second &&
          mesh->materialSlots[2].slotName == scene.Intern("Extra"));
    REQUIRE(mesh->sectionInfo.Size() == 1);
    CHECK(mesh->sectionInfo[0].lod == 2 && mesh->sectionInfo[0].info.materialIndex == 2);
    // 충돌 LOD는 당겨진 LOD를 따라간다.
    CHECK(mesh->lodForCollision == 1);
    CHECK(mesh->simpleCollision.spheres.Size() == 1 &&
          mesh->simpleCollision.spheres[0].radius == 4.0f);
}

// 따로 넣은 LOD와 번호가 겹치면 파일 LOD로 바꾸고 경고한다. 섹션 정보는 그 LOD 번호에 남고 슬롯
// 번호만 새 차례를 따른다.
TEST(StaticMeshImport_ReimportReplacesOverlappingLods) {
    KeepScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(scene.Reimport(context, 3, false));
    REQUIRE(context.warningCount == 1);
    CHECK(context.warningCodes[0] == AssetDiagnosticCode::ImportedLodReplaced &&
          context.warningDetails[0] == 2);
    const StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 5 && mesh->sectionInfo.Size() == 2);
    CHECK(mesh->sourceLods[2].importedWithBase && mesh->sourceLods[2].source.vertexCount == 4 &&
          mesh->sourceLods[2].importFile.path.IsEmpty());
    CHECK(mesh->sourceLods[3].reduction.baseLod == 1 && mesh->sourceLods[4].reduction.baseLod == 2);
    CHECK(mesh->sectionInfo[0].lod == 1 && mesh->sectionInfo[0].info.materialIndex == 0 &&
          mesh->sectionInfo[1].lod == 3 && mesh->sectionInfo[1].info.materialIndex == 2);
}

// 생성 LOD만 남으면 옛 슬롯은 섹션 정보가 쓰는 것만 남긴다(생성 LOD는 자기 슬롯 이름이 없다). 파일
// LOD가 대신한 생성 LOD의 축소 설정은 이어받지 않는다.
TEST(StaticMeshImport_ReimportGeneratedLodsKeepUsedSlots) {
    KeepScene scene;
    REQUIRE(scene.ready);
    {
        StaticMesh* value = scene.Mesh();
        auto held =
            scene.registry->ResolveForWrite<StaticMesh>(scene.registry->OwnerAccess(), scene.mesh);
        REQUIRE(held);
        auto unused = scene.registry->AddElement(scene.registry->OwnerAccess(), scene.mesh,
                                                 value->materialSlots);
        REQUIRE(unused);
        value->materialSlots[unused.Value()].slotName = scene.Intern("Unused");
        value->materialSlots[unused.Value()].importedSlotName = scene.Intern("Unused");
        // LOD 2를 원본 없는 생성 LOD로 바꾼다.
        value->sourceLods[2].hasSource = false;
        value->sourceLods[2].reduction.percentTriangles = 0.25f;
        value->sourceLods[3].reduction.percentTriangles = 0.5f;
    }

    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(scene.Reimport(context, 3, false));
    CHECK(context.warningCount == 1 && context.warningDetails[0] == 2);
    const StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr && mesh->sourceLods.Size() == 5);
    CHECK(mesh->sourceLods[2].hasSource && mesh->sourceLods[2].reduction.percentTriangles == 1.0f &&
          mesh->sourceLods[3].reduction.percentTriangles == 0.5f);
    REQUIRE(mesh->materialSlots.Size() == 3);
    CHECK(mesh->materialSlots[2].slotName == scene.Intern("Extra"));
}

// importedWithBase가 없던 때 만든 에셋: 파일이 준 LOD도 따로 넣은 것으로 보므로 번호가 겹치면
// 바꾸고 경고하며, 파일이 LOD를 덜 주면 남긴다.
TEST(StaticMeshImport_ReimportOldAssetWithoutLodRecord) {
    KeepScene scene;
    REQUIRE(scene.ready);
    scene.Mesh()->sourceLods[0].importedWithBase = false;
    scene.Mesh()->sourceLods[1].importedWithBase = false;
    {
        FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
        REQUIRE(scene.Reimport(context, 2, false));
        CHECK(context.warningCount == 1 && context.warningDetails[0] == 1);
        CHECK(scene.Mesh()->sourceLods.Size() == 5 && scene.Mesh()->sourceLods[1].importedWithBase);
    }

    scene.Mesh()->sourceLods[1].importedWithBase = false;
    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(scene.Reimport(context, 1, false));
    CHECK(context.warningCount == 0 && scene.Mesh()->sourceLods.Size() == 5);
}

// 재임포트에서 처음 생긴 출력은 새 임포트로 다룬다: 옛 값을 지키지 않는다.
TEST(StaticMeshImport_ReimportNewOutputUsesSpec) {
    KeepScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    context.newOutput = true;
    REQUIRE(scene.Reimport(context, 1, false));
    const StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    CHECK(mesh->sourceLods.Size() == 1 && mesh->materialSlots.Size() == 2 &&
          mesh->sectionInfo.IsEmpty() && mesh->simpleCollision.spheres.IsEmpty() &&
          mesh->lodForCollision == 0 && context.warningCount == 0);
}

// replaceSettingsOnReimport면 원본 쪽이 정본이라 LOD·슬롯·머티리얼·충돌이 모두 명세 값이다.
TEST(StaticMeshImport_ReimportReplaceDropsAddedLods) {
    KeepScene scene;
    REQUIRE(scene.ready);
    FakeContext context(*scene.registry, scene.mesh, scene.allocator, true);
    REQUIRE(scene.Reimport(context, 1, true));
    const StaticMesh* mesh = scene.Mesh();
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->sourceLods.Size() == 1 && mesh->materialSlots.Size() == 2);
    CHECK(mesh->materialSlots[1].material.Handle() == scene.material &&
          mesh->simpleCollision.spheres.IsEmpty() && context.warningCount == 0);
}

// 검증 실패의 코드·detail·순서. 모두 저장 전에 실패하므로 bulk를 넘기지 않는다.
TEST(StaticMeshImport_Rejects) {
    ImportScene scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    StaticMeshImportLod lods[StaticMeshMaxLods + 1];
    for (StaticMeshImportLod& lod : lods) {
        lod.source = &quad;
    }

    auto expect = [&](const StaticMeshImportSpec& spec, AssetDiagnosticCode code, uint64 detail,
                      ObjectHandle output) noexcept {
        FakeContext context(*scene.registry, output, scene.allocator);
        scene.AddReferences(context);
        const bool failed = !ImportStaticMesh(context, output, spec);
        return failed && context.failCount == 1 && context.failCode == code &&
               context.failDetail == detail && context.addedBulks == 0;
    };

    const ObjectHandle mesh = scene.mesh;

    // LOD 수, 원본 없는 LOD.
    StaticMeshImportSpec none;
    CHECK(expect(none, AssetDiagnosticCode::InvalidSetting, 0, mesh));
    StaticMeshImportSpec many;
    many.lods = Span<const StaticMeshImportLod>(lods);
    CHECK(expect(many, AssetDiagnosticCode::InvalidSetting, StaticMeshMaxLods + 1, mesh));
    StaticMeshImportLod twoLods[2];
    twoLods[0].source = &quad;
    StaticMeshImportSpec sourceless;
    sourceless.lods = Span<const StaticMeshImportLod>(twoLods);
    CHECK(expect(sourceless, AssetDiagnosticCode::InvalidSetting, 1, mesh));

    // 원본 검증(LOD 1 baked의 비유한 위치) — detail = LOD, meshFailure에 세부.
    MeshSource broken(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(broken));
    broken.Positions()[0].x = mesh_source_test::TestQuietNaN();
    StaticMeshImportLod brokenLods[2];
    brokenLods[0].source = &quad;
    brokenLods[1].bakedSource = &broken;
    StaticMeshImportSpec invalidMesh;
    invalidMesh.lods = Span<const StaticMeshImportLod>(brokenLods);
    CHECK(expect(invalidMesh, AssetDiagnosticCode::InvalidMeshData, 1, mesh));
    {
        FakeContext context(*scene.registry, mesh, scene.allocator);
        MeshDiagnostic failure;
        CHECK(!ImportStaticMesh(context, mesh, invalidMesh, &failure));
        CHECK(failure.code == AssetDiagnosticCode::InvalidMeshData &&
              failure.issue == MeshIssue::NonFinitePosition);
    }

    // 섹션 정보: 원본 검증이 먼저(위반 둘이면 InvalidMeshData), 순서, 음수 section, LOD 범위.
    MeshSectionInfoEntry entries[2];
    entries[0].section = 1;
    entries[1].section = 0;
    invalidMesh.sectionInfo = Span<const MeshSectionInfoEntry>(entries);
    CHECK(expect(invalidMesh, AssetDiagnosticCode::InvalidMeshData, 1, mesh));
    StaticMeshImportSpec sections = Basic(lods[0]);
    sections.sectionInfo = Span<const MeshSectionInfoEntry>(entries);
    CHECK(expect(sections, AssetDiagnosticCode::InvalidSetting, 1, mesh));
    MeshSectionInfoEntry single;
    single.section = -1;
    sections.sectionInfo = Span<const MeshSectionInfoEntry>(&single, 1);
    CHECK(expect(sections, AssetDiagnosticCode::InvalidSetting, 0, mesh));
    single.section = 0;
    single.lod = 1;
    CHECK(expect(sections, AssetDiagnosticCode::InvalidSetting, 0, mesh));
    single.lod = -1;
    CHECK(expect(sections, AssetDiagnosticCode::InvalidSetting, 0, mesh));

    // 이름(잘못된 UTF-8)·프로파일 키(빈 키, Name 비교로 겹침).
    StaticMeshImportSlot badName;
    badName.slotName = StringView("\xFF\xFE", 2);
    StaticMeshImportSpec names = Basic(lods[0]);
    names.slots = Span<const StaticMeshImportSlot>(&badName, 1);
    CHECK(expect(names, AssetDiagnosticCode::InvalidSetting, 0, mesh));
    const StaticMeshImportInt emptyKey[1] = {{"", 1}};
    StaticMeshImportSpec profiles = Basic(lods[0]);
    profiles.minLodPerPlatform = Span<const StaticMeshImportInt>(emptyKey);
    CHECK(expect(profiles, AssetDiagnosticCode::InvalidSetting, 0, mesh));
    const StaticMeshImportInt duplicate[2] = {{"Android", 1}, {"ANDROID", 2}};
    profiles.minLodPerPlatform = Span<const StaticMeshImportInt>(duplicate);
    CHECK(expect(profiles, AssetDiagnosticCode::InvalidSetting, 0, mesh));

    // 충돌: 볼록 수 불일치, 잘못된 볼록 형상(점 3개), 잘못된 구(반지름 음수).
    SimpleCollision collision(scene.allocator);
    REQUIRE(collision.convexes.TryPushBack(CollisionConvex{}));
    StaticMeshImportSpec convex = Basic(lods[0]);
    convex.collision = &collision;
    CHECK(expect(convex, AssetDiagnosticCode::InvalidCollisionData, 0, mesh));
    ConvexGeometry thin(scene.allocator);
    REQUIRE(thin.vertices.TryPushBack(Vec3d(0.0, 0.0, 0.0)));
    REQUIRE(thin.vertices.TryPushBack(Vec3d(1.0, 0.0, 0.0)));
    REQUIRE(thin.vertices.TryPushBack(Vec3d(0.0, 1.0, 0.0)));
    const ConvexGeometry thins[1] = {Move(thin)};
    convex.convexes = Span<const ConvexGeometry>(thins);
    CHECK(expect(convex, AssetDiagnosticCode::InvalidCollisionData, 0, mesh));
    SimpleCollision spheres(scene.allocator);
    CollisionSphere sphere;
    sphere.radius = -1.0f;
    REQUIRE(spheres.spheres.TryPushBack(sphere));
    StaticMeshImportSpec badSphere = Basic(lods[0]);
    badSphere.collision = &spheres;
    CHECK(expect(badSphere, AssetDiagnosticCode::InvalidCollisionData, 0, mesh));

    // 참조: 슬롯 0 overlay에 메시(위치 1), 슬롯 하나 뒤 distance field 자리에 머티리얼(위치 3),
    // 없는 id(OpenAsset 진단 그대로), 출력이 StaticMesh가 아님.
    StaticMeshImportSlot overlay;
    overlay.overlayMaterial = CollisionAsset;
    StaticMeshImportSpec references = Basic(lods[0]);
    references.slots = Span<const StaticMeshImportSlot>(&overlay, 1);
    CHECK(expect(references, AssetDiagnosticCode::TypeMismatch, 1, mesh));
    overlay.overlayMaterial = AssetId{};
    references.distanceFieldReplacementMesh = MaterialAsset;
    CHECK(expect(references, AssetDiagnosticCode::TypeMismatch, 3, mesh));
    references.distanceFieldReplacementMesh = AssetId{Guid{0x1234ull, 0x5678ull}};
    CHECK(expect(references, AssetDiagnosticCode::MissingDependency, 0, mesh));
    CHECK(expect(Basic(lods[0]), AssetDiagnosticCode::TypeMismatch, 0, scene.material));
}

// MeshSource::Load(bulk 원본): 크기·SHA-256 불일치는 CorruptPackage(BulkUnreadable)·TypeMismatch,
// 빈 ref는 InvalidArgument, 없는 id는 원본의 오류(NotFound)다.
TEST(StaticMeshImport_LoadFromBulkSourceChecksRefs) {
    ImportScene scene;
    REQUIRE(scene.ready);
    MemoryBulkSource bulk(scene.allocator);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    MeshSourceData data(scene.allocator);
    REQUIRE(quad.Store(bulk, scene.names, data));
    MeshSource read(scene.allocator);
    REQUIRE(read.Load(data, bulk, scene.names));
    auto fails = [&](void (*mutate)(MeshSourceData&) noexcept, ErrorCode error) noexcept {
        MeshSourceData copy(scene.allocator);
        copy.vertexCount = data.vertexCount;
        copy.cornerCount = data.cornerCount;
        copy.edgeCount = data.edgeCount;
        copy.polygonCount = data.polygonCount;
        copy.triangleCount = data.triangleCount;
        copy.polygonGroupCount = data.polygonGroupCount;
        copy.topology = data.topology;
        CHECK(copy.attributes.TryAppend(data.attributes.View()));
        mutate(copy);
        MeshSource out(scene.allocator);
        MeshDiagnostic failure;
        auto loaded = out.Load(copy, bulk, scene.names, &failure);
        return !loaded && loaded.Error() == error &&
               failure.code == AssetDiagnosticCode::CorruptPackage &&
               failure.issue == MeshIssue::BulkUnreadable;
    };
    CHECK(fails([](MeshSourceData& d) noexcept { d.topology.rawBytes += 1; },
                ErrorCode::TypeMismatch));
    CHECK(fails([](MeshSourceData& d) noexcept { d.topology.hash.bytes[0] ^= 1; },
                ErrorCode::TypeMismatch));
    CHECK(fails([](MeshSourceData& d) noexcept { d.topology = BulkDataRef{}; },
                ErrorCode::InvalidArgument));
    CHECK(fails([](MeshSourceData& d) noexcept { d.topology.bulkId = 999; }, ErrorCode::NotFound));
}

} // namespace static_mesh_import_tests_file
