#include "MeshCookNuggetScene.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetKey.h>
#include <Config/ConfigContext.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/VertexFormat.h>
#include <HostConfig/HostSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/StaticMeshCook.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsShapeCook.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 정적 메시 쿠킹 처리기 시험이다(Docs/Design/MeshAnimationAssets 5.5.2절): 쿠킹 패키지(EditorOnly
// 없음·renderData 검증 통과·LOD 덩어리 bulk의 index·자동 화면 크기·대상 프로파일 값), 서버 프로파일
// (stream 없음, 섹션·bounds 남음), GL 색 형식, LOD 입력(원본 없는 LOD 빼기·경고·번호 당기기, 축소
// 활성 원본 빌드·경고, baked 원본), 실패(LOD 없음·LOD 수 초과·타입)와 에디터 객체 되돌리기, 너겟
// (미적중 → Put → 적중·verify·손상 적중 미적중), 너겟 머리 왕복·손상, 자동 화면 크기, 처리기 등록.
using namespace rocks;
namespace static_mesh_cook_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;

using graphics::VertexFormat;
using rocks::asset_database_test::TempProject;

namespace {

AssetId MeshId(uint64 seed) noexcept {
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
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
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

    Result<void> Cook(const StaticMeshCookProcessor& processor, CookOut& out,
                      NuggetCache* nuggets = nullptr, bool verify = false,
                      CookDependencyOpener* dependencies = nullptr) noexcept {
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
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.dependencies = dependencies;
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
    AssetId otherAsset{};
    MemoryBulkSource otherBulk{allocator};
    TargetProfile profile;
    AssetIndexEntry entry;
    bool ready = false;
};

// 쿠킹·로드해 메시를 돌려준다(실패하면 null). 로드한 메시는 ValidateStaticMesh를 통과해야 한다.
const StaticMesh* CookAndLoad(CookScene& scene, const StaticMeshCookProcessor& processor,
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

usize CountWarnings(const CookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == code && warning.warning ? 1 : 0;
    }

    return count;
}

} // namespace

// 쿠킹 패키지: renderData LOD 하나(검증·index 통과, LOD 덩어리 bulk 4 KiB 정렬), EditorOnly(원본
// LOD) 없음, 자동 화면 크기 2.0, bounds는 사각형(확장 없음), 에디터 객체 되돌림.
TEST(StaticMeshCook_CookedPackage) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.positiveBoundsExtension = Vec3d(0.0, 0.0, 10.0);
        return true;
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    // UV 없는 사각형이라 라이트맵 UV 배치가 실패한 경고 하나뿐이다(빌드는 계속 — Docs/Design/Ignis
    // 14.7.2절).
    CHECK(processor.Builds() == 1 && out.warnings.Size() == 1 &&
          CountWarnings(out, AssetDiagnosticCode::LightmapUvPackFailed) == 1);
    CHECK(mesh->sourceLods.IsEmpty());
    REQUIRE(mesh->renderData.lods.Size() == 1);
    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    CHECK(lod.screenSize == StaticMeshLod0ScreenSize && lod.vertexCount == 4 &&
          lod.sections.Size() == 1 && lod.sections[0].triangleCount == 2);
    CHECK(lod.positions.vertexFormat == graphics::VertexFormatNumber(VertexFormat::Float3) &&
          lod.colors.vertexFormat == MeshRenderStreamNone && !lod.data.IsEmpty());
    CHECK(mesh->renderData.box.max.x == 100.0 && mesh->renderData.box.max.z == 0.0);
    CHECK(StaticMeshExtendedBounds(*mesh).box.max.z == 10.0);
    CHECK(scene.EditorUntouched());
}

// 라이트맵 설정 제약(Docs/Design/Ignis 14.7.3절): 쿠킹 패키지 값은 render 경로 제약을 거친다.
// UV 없는 사각형은 생성 채널 하나만 더해 채널 2개이므로 좌표 번호 3은 1, 해상도 0은 4가 되고
// 바뀐 필드마다 LightmapSettingAdjusted 경고(setting = 필드)가 난다. 에디터 객체는 그대로다.
TEST(StaticMeshCook_LightmapRestrictions) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.lightMapResolution = 0;
        value.lightMapCoordinateIndex = 3;
        return true;
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    CHECK(StaticMeshRenderLodTexCoordCount(mesh->renderData.lods[0]) == 2);
    CHECK(mesh->lightMapResolution == StaticMeshMinLightMapResolution &&
          mesh->lightMapCoordinateIndex == 1);
    CHECK(CountWarnings(out, AssetDiagnosticCode::LightmapSettingAdjusted) == 2);
    usize fields = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.code != AssetDiagnosticCode::LightmapSettingAdjusted) {
            continue;
        }

        const uint32 expected =
            static_cast<uint32>(fields == 0 ? StaticMeshLightmapField::LightMapResolution
                                            : StaticMeshLightmapField::LightMapCoordinateIndex);
        CHECK(warning.setting == expected);
        ++fields;
    }

    CHECK(scene.EditorUntouched());
    CHECK(scene.Edit([](StaticMesh& value) noexcept {
        return value.lightMapResolution == 0 && value.lightMapCoordinateIndex == 3;
    }));

    // 생성을 끄면 채널은 원본 그대로(UV 없음 → 렌더 채널 0개, 세는 값은 1)이고 좌표 번호 0은
    // 그대로, 경고도 없다.
    CookScene plain;
    REQUIRE(plain.ready);
    REQUIRE(plain.Make(2));
    REQUIRE(plain.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.generateLightmapUVs = false;
        value.lightMapCoordinateIndex = 0;
        return true;
    }));
    CookOut plainOut(plain.allocator);
    Loaded plainLoaded;
    const StaticMesh* plainMesh = CookAndLoad(plain, processor, plainOut, plainLoaded);
    REQUIRE(plainMesh != nullptr);
    REQUIRE(plainMesh->renderData.lods.Size() == 1);
    CHECK(plainMesh->renderData.lods[0].texCoords.IsEmpty());
    CHECK(plainMesh->lightMapCoordinateIndex == 0 && plainOut.warnings.IsEmpty());
}

// 대상 프로파일 값: minLod·numStreamedLods는 프로파일 값, 화면 크기(자동 끔)도 프로파일 값.
TEST(StaticMeshCook_ProfileValues) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(2, 2));
    const Name windows = scene.names.TryIntern("Windows").Value();
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.autoComputeLodScreenSize = false;
        value.sourceLods[0].screenSize.defaultValue = 1.0f;
        value.sourceLods[1].screenSize.defaultValue = 0.5f;
        value.minLod.defaultValue = 0;
        return value.sourceLods[1].screenSize.perPlatform.Insert(windows, 0.3f).IsOk() &&
               value.minLod.perPlatform.Insert(windows, 1).IsOk() &&
               value.numStreamedLods.perPlatform.Insert(windows, 1).IsOk();
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 2);
    CHECK(mesh->renderData.lods[0].screenSize == 1.0f &&
          mesh->renderData.lods[1].screenSize == 0.3f);
    CHECK(mesh->minLod.defaultValue == 1 && mesh->minLod.perPlatform.IsEmpty() &&
          mesh->numStreamedLods.defaultValue == 1);
    CHECK(scene.EditorUntouched());
}

// 서버 프로파일(backend 없음): stream·data 없음, 섹션·정점 수·bounds 남음.
TEST(StaticMeshCook_ServerProfile) {
    CookScene scene("");
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(3));
    // 라이트맵 설정은 장치 없는 프로파일에서 제약을 거치지 않는다(UV stream을 버려 채널 수를 셀 수
    // 없다 — Docs/Design/Ignis 14.7.3절).
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.lightMapResolution = 0;
        value.lightMapCoordinateIndex = 1;
        return true;
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    CHECK(lod.data.IsEmpty() && lod.positions.byteSize == 0 && lod.indices.byteSize == 0 &&
          lod.texCoords.IsEmpty() && lod.vertexCount == 4 && lod.sections.Size() == 1);
    CHECK(mesh->renderData.box.max.y == 100.0);
    CHECK(mesh->lightMapResolution == 0 && mesh->lightMapCoordinateIndex == 1);
    CHECK(CountWarnings(out, AssetDiagnosticCode::LightmapSettingAdjusted) == 0);
}

// GL 프로파일은 색을 UByte4Unorm으로 쓴다(색 있는 메시 — 흰색 아님).
TEST(StaticMeshCook_GlColorFormat) {
    CookScene scene("OpenGL");
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(4));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        MeshSource quad(scene.allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        auto color = quad.AddAttribute(MeshElement::Corner, MeshAttributeName::Color,
                                       MeshValueType::Vec4, 1);
        if (!color) {
            return false;
        }

        const float values[4] = {0.5f, 0.25f, 0.0f, 1.0f};
        Span<float> colors = quad.FloatValues(color.Value(), 0);
        if (colors.Size() != 16) {
            return false;
        }

        for (usize at = 0; at < colors.Size(); ++at) {
            colors[at] = values[at % 4];
        }

        return quad.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods[0].colors.vertexFormat ==
          graphics::VertexFormatNumber(VertexFormat::UByte4Unorm));
    CHECK(StaticMeshColorFormat(scene.profile) == MeshColorFormat::UByte4Unorm);
}

// LOD 입력: 원본·baked 없는 LOD는 빠지고(경고, 번호 당김, minLod·lodForCollision 옮김), 축소 활성
// 원본은 축소 없이 빌드(경고), baked 원본은 크기·재계산 없이 빌드.
TEST(StaticMeshCook_LodInputs) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(5, 3));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        value.sourceLods[2].reduction.percentTriangles = 0.5f;
        value.minLod.defaultValue = 2;
        value.lodForCollision = 5;
        return true;
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods.Size() == 2 && processor.Builds() == 2);
    CHECK(CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 2);
    // 원본 LOD 2 → 쿠킹 LOD 1, 범위 밖 5 → 마지막.
    CHECK(mesh->minLod.defaultValue == 1 && mesh->lodForCollision == 1);
    // 자동 화면 크기: 2.0, 0.75.
    CHECK(mesh->renderData.lods[1].screenSize == 0.75f);
    CHECK(scene.EditorUntouched(2, 5));

    // baked: 생성 LOD에 baked가 있으면 그것을 쓴다(크기 1 — 원본 buildScale을 무시).
    CookScene baked;
    REQUIRE(baked.ready);
    REQUIRE(baked.Make(6, 1));
    REQUIRE(baked.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod& lod = value.sourceLods[0];
        lod.hasSource = false;
        lod.hasBakedSource = true;
        lod.build.buildScale = Vec3d(2.0, 2.0, 2.0);
        MeshSource quad(baked.allocator);
        return mesh_source_test::BuildQuad(quad) &&
               quad.Store(baked.sourceBulk, baked.names, lod.bakedSource).IsOk();
    }));
    CookOut bakedOut(baked.allocator);
    Loaded bakedLoaded;
    const StaticMesh* bakedMesh = CookAndLoad(baked, processor, bakedOut, bakedLoaded);
    REQUIRE(bakedMesh != nullptr);
    CHECK(bakedMesh->renderData.box.max.x == 100.0 && bakedOut.warnings.IsEmpty());
    // baked LOD는 라이트맵 UV를 만들지 않는다(UV 없는 사각형 → 채널 0, 배치 실패 경고 없음 —
    // Docs/Design/Ignis 14.7.2절).
    CHECK(bakedMesh->renderData.lods.Size() == 1 &&
          bakedMesh->renderData.lods[0].texCoords.IsEmpty());
}

// 실패: 쓸 LOD 없음 InvalidSource, 원본 LOD 9개 InvalidSetting. 에디터 객체는 그대로다.
TEST(StaticMeshCook_Failures) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(7, 1));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        return true;
    }));
    CookOut none(scene.allocator);
    auto failed = scene.Cook(processor, none);
    CHECK(!failed && none.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(scene.EditorUntouched());
    REQUIRE(scene.Make(8, StaticMeshMaxLods + 1));
    CookOut many(scene.allocator);
    auto tooMany = scene.Cook(processor, many);
    CHECK(!tooMany && many.failure.code == AssetDiagnosticCode::InvalidSetting);
    CHECK(scene.EditorUntouched());
}

// 너겟: 미적중 → Put → 적중(빌드 없음, 같은 패키지 byte) → verify(다시 빌드, 일치) → 손상 적중은
// 미적중으로 다시 빌드한다.
TEST(StaticMeshCook_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-nuggets");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(9, 2));
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    const ContentHash key = processor.LastNuggetKey();
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    CHECK(first.sink.Bytes().Size() == second.sink.Bytes().Size() &&
          platform::MemoryEquals(first.sink.Bytes().Data(), second.sink.Bytes().Data(),
                                 first.sink.Bytes().Size()));
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));
    CHECK(processor.Builds() == 4);
    CHECK(scene.EditorUntouched());

    // 손상 적중(머리만 있고 LOD byte 없음)은 받지 않는다.
    Array<NuggetValue> broken(scene.allocator);
    NuggetValue head(scene.allocator);
    head.id = NuggetSccValueId(0, 0);
    REQUIRE(head.bytes.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>("bad"), 3)));
    REQUIRE(broken.TryPushBack(Move(head)));
    REQUIRE(nuggets.Replace(key, scene.asset, broken));
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.Builds() == 6);
    CHECK(rebuilt.sink.Bytes().Size() == first.sink.Bytes().Size());
}

// 너겟 머리 물리 꼬리 시험 값이다: convex 둘(byte 수 HeaderConvexBytes·0)과 삼각형
// HeaderTriangleBytes, 삼각형 슬롯 둘(HeaderSlotA·HeaderSlotB — 판 4). 꼬리는 convex 수 u32 +
// convex마다 u64 + 삼각형 u64 + 삼각형 기대 u8 + 슬롯 수 u32 + 슬롯마다 u16이고, convex 수 칸의
// 최상위 byte 자리가 HeaderConvexCountHighByte다.
constexpr uint64 HeaderConvexBytes = 16;
constexpr uint64 HeaderTriangleBytes = 32;
constexpr uint16 HeaderSlotA = 3;
constexpr uint16 HeaderSlotB = 7;
constexpr usize HeaderSlotTailBytes = 4 + 2 * 2;
constexpr usize HeaderPhysicsTailBytes = 4 + 2 * 8 + 8 + 1 + HeaderSlotTailBytes;
constexpr usize HeaderConvexCountHighByte = 3;
// 슬롯 수 칸을 상한(StaticMeshNuggetMaxTriangleSlots) 너머로 바꾸는 값이다.
constexpr uint8 HeaderSlotCountBeyond = StaticMeshNuggetMaxTriangleSlots + 1;

// 너겟 머리 왕복과 손상(버전·LOD 수·남는 byte·flag 값·물리 꼬리).
TEST(StaticMeshCook_NuggetHeader) {
    SystemAllocator allocator;
    StaticMeshRenderData data(allocator);
    StaticMeshRenderLod lod(allocator);
    lod.vertexCount = 4;
    lod.data.rawBytes = 128;
    lod.positions = MeshRenderStream{3, 0, 48};
    REQUIRE(lod.texCoords.TryPushBack(MeshRenderStream{14, 80, 32}));
    MeshRenderSection section;
    section.triangleCount = 2;
    section.maxVertex = 3;
    section.forceOpaque = true;
    REQUIRE(lod.sections.TryPushBack(section));
    REQUIRE(data.lods.TryPushBack(Move(lod)));
    data.box = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(1.0, 2.0, 3.0));
    data.sphereRadius = 4.0;
    const MeshCookWarning warnings[1] = {{AssetDiagnosticCode::MaterialSlotFallback, 0}};
    StaticMeshNuggetPhysics physics(allocator);
    REQUIRE(physics.convexBytes.TryPushBack(HeaderConvexBytes));
    REQUIRE(physics.convexBytes.TryPushBack(0));
    physics.triangleBytes = HeaderTriangleBytes;
    physics.trianglesExpected = true;
    REQUIRE(physics.triangleSlots.TryPushBack(HeaderSlotA));
    REQUIRE(physics.triangleSlots.TryPushBack(HeaderSlotB));
    Array<uint8> header(allocator);
    REQUIRE(
        WriteStaticMeshNuggetHeader(data, Span<const MeshCookWarning>(warnings), physics, header));
    StaticMeshRenderData read(allocator);
    Array<MeshCookWarning> readWarnings(allocator);
    StaticMeshNuggetPhysics readPhysics(allocator);
    REQUIRE(ReadStaticMeshNuggetHeader(header.View(), read, readWarnings, readPhysics));
    REQUIRE(read.lods.Size() == 1 && readWarnings.Size() == 1);
    REQUIRE(readPhysics.convexBytes.Size() == 2);
    CHECK(readPhysics.convexBytes[0] == HeaderConvexBytes && readPhysics.convexBytes[1] == 0 &&
          readPhysics.triangleBytes == HeaderTriangleBytes && readPhysics.trianglesExpected);
    REQUIRE(readPhysics.triangleSlots.Size() == 2);
    CHECK(readPhysics.triangleSlots[0] == HeaderSlotA &&
          readPhysics.triangleSlots[1] == HeaderSlotB);
    CHECK(readWarnings[0].code == AssetDiagnosticCode::MaterialSlotFallback);
    CHECK(read.box.min.z == -3.0 && read.sphereRadius == 4.0 && read.lods[0].vertexCount == 4 &&
          read.lods[0].data.rawBytes == 128 && read.lods[0].texCoords.Size() == 1 &&
          read.lods[0].texCoords[0].offset == 80 && read.lods[0].sections[0].forceOpaque &&
          !read.lods[0].sections[0].recomputeTangent);
    // 접선 다시 구하기 다섯 부호가 왕복한다(끔·마스크 없음·채널 셋).
    struct TangentCase {
        bool recompute;
        SkinVertexColorChannel channel;
    };
    constexpr TangentCase TangentCases[] = {{false, SkinVertexColorChannel::None},
                                            {true, SkinVertexColorChannel::None},
                                            {true, SkinVertexColorChannel::Red},
                                            {true, SkinVertexColorChannel::Green},
                                            {true, SkinVertexColorChannel::Blue}};
    for (const TangentCase& tangent : TangentCases) {
        MeshRenderSection& edited = data.lods[0].sections[0];
        edited.recomputeTangent = tangent.recompute;
        edited.recomputeTangentsVertexMaskChannel = tangent.channel;
        Array<uint8> bytes(allocator);
        REQUIRE(WriteStaticMeshNuggetHeader(data, Span<const MeshCookWarning>(warnings), physics,
                                            bytes));
        CHECK(bytes.Size() == header.Size());
        StaticMeshRenderData out(allocator);
        Array<MeshCookWarning> outWarnings(allocator);
        StaticMeshNuggetPhysics outPhysics(allocator);
        REQUIRE(ReadStaticMeshNuggetHeader(bytes.View(), out, outWarnings, outPhysics));
        const MeshRenderSection& back = out.lods[0].sections[0];
        CHECK(back.recomputeTangent == tangent.recompute &&
              back.recomputeTangentsVertexMaskChannel == tangent.channel);
    }

    // 손상: 버전(판 1 포함), LOD 수(9), 마지막 byte 더함·뺌, 섹션 접선 부호 5(물리 꼬리 앞 마지막
    // byte), 그 앞 섹션 flag 2, convex 수 상한 초과, 삼각형 기대 flag 2, 슬롯 수 상한 초과.
    auto rejects = [&](void (*mutate)(Array<uint8>&) noexcept) noexcept {
        Array<uint8> broken(allocator);
        CHECK(broken.TryAppend(header.View()));
        mutate(broken);
        StaticMeshRenderData out(allocator);
        Array<MeshCookWarning> outWarnings(allocator);
        StaticMeshNuggetPhysics outPhysics(allocator);
        return ReadStaticMeshNuggetHeader(broken.View(), out, outWarnings, outPhysics).Error() ==
               ErrorCode::CorruptData;
    };
    CHECK(rejects([](Array<uint8>& b) noexcept { b[0] = 9; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[0] = 1; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[4] = 9; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { (void)b.TryPushBack(0); }));
    CHECK(rejects([](Array<uint8>& b) noexcept { (void)b.TryPopBack(); }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[b.Size() - HeaderPhysicsTailBytes - 1] = 5; }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[b.Size() - HeaderPhysicsTailBytes - 2] = 2; }));
    CHECK(rejects([](Array<uint8>& b) noexcept {
        b[b.Size() - HeaderPhysicsTailBytes + HeaderConvexCountHighByte] = 0xff;
    }));
    CHECK(rejects([](Array<uint8>& b) noexcept { b[b.Size() - HeaderSlotTailBytes - 1] = 2; }));
    CHECK(rejects([](Array<uint8>& b) noexcept {
        b[b.Size() - HeaderSlotTailBytes] = HeaderSlotCountBeyond;
    }));
}

// 자동 화면 크기(UE 식 — 2.0, 0.75^i)와 색·장치 판정, 처리기 등록.
TEST(StaticMeshCook_HelpersAndRegistration) {
    float sizes[4] = {};
    StaticMeshAutoScreenSizes(Span<float>(sizes, 4));
    CHECK(sizes[0] == 2.0f && sizes[1] == 0.75f && sizes[2] == 0.5625f && sizes[3] == 0.421875f);
    CookScene scene;
    REQUIRE(scene.ready);
    CHECK(StaticMeshProfileHasDevice(scene.profile) &&
          StaticMeshColorFormat(scene.profile) == MeshColorFormat::Bgra8Unorm);
    // 미리보기 OpenGL 장치도 쿠킹 메시를 그린다(Renderer 31.10절 RS8c2 — GLES에 BGRA 정점 형식이
    // 없다).
    {
        TargetProfile preview(scene.allocator);
        REQUIRE(preview.graphicsBackends.TryEmplaceBack(scene.allocator));
        REQUIRE(preview.graphicsBackends[0].TryAssign("D3D12"));
        CHECK(StaticMeshColorFormat(preview) == MeshColorFormat::Bgra8Unorm);
        REQUIRE(preview.previewGraphicsBackends.TryEmplaceBack(scene.allocator));
        REQUIRE(preview.previewGraphicsBackends[0].TryAssign("OpenGL"));
        CHECK(StaticMeshColorFormat(preview) == MeshColorFormat::UByte4Unorm);
    }

    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    StaticMeshCookProcessor processor;
    CHECK(RegisterStaticMeshCookProcessors(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterStaticMeshCookProcessors(&processor, table));
    auto found = table.Find(TypeIdOf<StaticMesh>());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
}

// 너겟 키: 슬롯 이름·섹션 정보·빌드 설정·장치 유무는 키를 바꾸고, 화면 크기·minLod·bounds 확장은
// 바꾸지 않는다. 적중에서도 빌드 경고(슬롯 대체)가 미적중과 같은 순서로 나온다. 서버 프로파일도
// 적중한다(값은 머리와 물리 쿠킹 형상 — LOD 값 없음).
TEST(StaticMeshCook_NuggetKeysAndWarnings) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-keys");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(10, 1));
    const Name fallback = scene.names.TryIntern("Missing").Value();
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.materialSlots[0].importedSlotName = fallback;
        return true;
    }));
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    const ContentHash base = processor.LastNuggetKey();
    CHECK(CountWarnings(miss, AssetDiagnosticCode::MaterialSlotFallback) == 1);
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 1);
    REQUIRE(hit.warnings.Size() == miss.warnings.Size());
    for (usize index = 0; index < hit.warnings.Size(); ++index) {
        CHECK(hit.warnings[index].code == miss.warnings[index].code &&
              hit.warnings[index].setting == miss.warnings[index].setting);
    }

    auto keyAfter = [&](auto&& edit) noexcept {
        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        return processor.LastNuggetKey();
    };
    // 바꾸지 않는 값.
    CHECK(keyAfter([](StaticMesh& value) noexcept {
              value.sourceLods[0].screenSize.defaultValue = 0.5f;
              value.autoComputeLodScreenSize = false;
              value.minLod.defaultValue = 1;
              value.positiveBoundsExtension = Vec3d(1.0, 2.0, 3.0);
              return true;
          }) == base);
    // 바꾸는 값.
    const ContentHash slotKey = keyAfter([](StaticMesh& value) noexcept {
        value.materialSlots[0].importedSlotName = Name{};
        return true;
    });
    CHECK(slotKey != base);
    const ContentHash sectionKey = keyAfter([](StaticMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.forceOpaque = true;
        return value.sectionInfo.TryPushBack(entry).IsOk();
    });
    CHECK(sectionKey != slotKey);
    const ContentHash disabledKey = keyAfter([](StaticMesh& value) noexcept {
        value.sectionInfo[0].info.disabled = true;
        return true;
    });
    CHECK(disabledKey != sectionKey);
    const ContentHash settingKey = keyAfter([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.useFullPrecisionUVs = true;
        return true;
    });
    CHECK(settingKey != disabledKey);
    // 라이트맵 UV 생성 설정은 빌드 입력이라 키를 바꾸고, 해상도·좌표 번호는 쿠킹 LOD로 매번 제약을
    // 계산하므로 바꾸지 않는다(Docs/Design/Ignis 14.7.3절).
    const ContentHash lightmapKey = keyAfter([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.dstLightmapIndex = 2;
        return true;
    });
    CHECK(lightmapKey != settingKey);
    CHECK(keyAfter([](StaticMesh& value) noexcept {
              value.lightMapResolution = 256;
              value.lightMapCoordinateIndex = 0;
              return true;
          }) == lightmapKey);
    scene.profile.graphicsBackends.Clear();
    const ContentHash serverKey = keyAfter([](StaticMesh&) noexcept { return true; });
    CHECK(serverKey != lightmapKey);
    const uint64 builds = processor.Builds();
    CookOut serverHit(scene.allocator);
    REQUIRE(scene.Cook(processor, serverHit, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds);
    Loaded loaded;
    REQUIRE(scene.Load(serverHit.sink.Bytes(), loaded));
    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 1);
    CHECK(mesh->renderData.lods[0].data.IsEmpty() &&
          mesh->renderData.lods[0].sections[0].forceOpaque &&
          mesh->renderData.lods[0].sections[0].disabled);
}

namespace {

// 반폭 half 정육면체 점 여덟이다.
void CubeCorners(double half, Vec3d (&out)[8]) noexcept {
    for (int corner = 0; corner < 8; ++corner) {
        out[corner] = Vec3d((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                            (corner & 4) != 0 ? half : -half);
    }
}

constexpr double PhysicsCubeHalf = 10.0;
constexpr double PhysicsCubeLift = 5.0;

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

} // namespace

// PhysicsModule 7.1.30절 PH6e3b: convex 둘(정육면체 — transform이 위로 올림, 한 점에 모인 점 넷 —
// hull 거부)과 충돌 섹션이 있는 메시를 쿠킹하면 cookedCollision 형식이 기본 설정 값이고 convex
// ref는 [있음, 빔], 삼각형 ref가 있다. byte는 Physics 쿠킹 API에 같은 원천(구운 점·쿠킹 LOD
// 삼각형)을 준 결과와 같고 해시도 같다. 거부한 convex는 경고 하나다(setting = convex 번호). 장치
// 없는 프로파일도 삼각형 ref가 있다. 너겟 적중이 같은 패키지를 주고 verify가 통과하며, 머리 판 1
// 값은 미적중이다. 에디터 객체는 되돌려진다.
TEST(StaticMeshCook_PhysicsShapes) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(11, 1));
    Vec3d cube[8];
    CubeCorners(PhysicsCubeHalf, cube);
    const Transform lift(Quatd::Identity(), Vec3d(0.0, 0.0, PhysicsCubeLift), Vec3d(1.0, 1.0, 1.0));
    const Vec3d collapsed[4] = {Vec3d::Zero(), Vec3d::Zero(), Vec3d::Zero(), Vec3d::Zero()};
    REQUIRE(scene.AddConvex(Span<const Vec3d>(cube, 8), lift));
    REQUIRE(scene.AddConvex(Span<const Vec3d>(collapsed, 4), Transform::Identity()));

    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(package != nullptr);
    const StaticMeshCookedCollision& cooked = mesh->cookedCollision;
    const PhysicsSettings settings;
    const CookedShapeFormat current =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    REQUIRE(cooked.IsPresent() && cooked.convexes.Size() == 2);
    CHECK(CookedShapeFormatMismatch(cooked.format, current, true) == nullptr);
    CHECK(!cooked.convexes[0].IsEmpty() && cooked.convexes[1].IsEmpty());
    REQUIRE(!cooked.triangles.IsEmpty());
    REQUIRE(out.warnings.Size() >= 1);
    usize physicsWarnings = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.code == AssetDiagnosticCode::InvalidSource) {
            ++physicsWarnings;
            CHECK(warning.warning && warning.setting == 1);
        }
    }

    CHECK(physicsWarnings == 1);

    // 같은 원천으로 Physics 쿠킹 API를 부른 결과와 byte·해시가 같다.
    Vec3d lifted[8];
    for (int corner = 0; corner < 8; ++corner) {
        lifted[corner] = lift.TransformPoint(cube[corner]);
    }

    CookedShape expectedHull(scene.allocator);
    REQUIRE(CookConvexShape(Span<const Vec3d>(lifted, 8), settings, expectedHull));
    auto hullBytes = package->BulkBytes(cooked.convexes[0]);
    REQUIRE(hullBytes);
    CHECK(SameBytes(hullBytes.Value(), expectedHull.bytes.View()));
    CHECK(cooked.convexes[0].hash == expectedHull.hash);
    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    auto lodBytes = package->BulkBytes(lod.data);
    REQUIRE(lodBytes);
    Array<Vec3d> vertices(scene.allocator);
    Array<uint32> indices(scene.allocator);
    Array<uint16> slots(scene.allocator);
    REQUIRE(ExtractStaticMeshCollisionTriangles(lod, lodBytes.Value(), vertices, indices, &slots));
    CookedShape expectedTriangles(scene.allocator);
    REQUIRE(CookTriangleMeshShape(vertices.View(), indices.View(), settings, expectedTriangles,
                                  slots.View()));
    auto triangleBytes = package->BulkBytes(cooked.triangles);
    REQUIRE(triangleBytes);
    CHECK(SameBytes(triangleBytes.Value(), expectedTriangles.bytes.View()));
    // 삼각형 슬롯 표(PhysicsModule 7.1.32절 PH7b2b — 시험 섹션은 슬롯 0 하나).
    REQUIRE(cooked.triangleSlots.Size() == expectedTriangles.materialSlots.Size());
    REQUIRE(cooked.triangleSlots.Size() == 1);
    CHECK(cooked.triangleSlots[0] == 0);
    CHECK(scene.EditorUntouched());

    // 너겟: 미적중 → 적중(빌드 없음, 같은 패키지) → verify. 머리 판 1 값은 미적중이다.
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-physics");
    REQUIRE(nuggets.ready);
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    const uint64 builds = processor.Builds();
    const ContentHash key = processor.LastNuggetKey();
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds);
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    CHECK(CountWarnings(hit, AssetDiagnosticCode::InvalidSource) == 1);
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));

    Array<NuggetValue> old(scene.allocator);
    NuggetValue head(scene.allocator);
    head.id = NuggetSccValueId(0, 0);
    StaticMeshRenderData shape(scene.allocator);
    StaticMeshNuggetPhysics none(scene.allocator);
    REQUIRE(WriteStaticMeshNuggetHeader(shape, Span<const MeshCookWarning>(), none, head.bytes));
    head.bytes[0] = 1;
    REQUIRE(old.TryPushBack(Move(head)));
    REQUIRE(nuggets.Replace(key, scene.asset, old));
    const uint64 beforeOld = processor.Builds();
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, nuggets.cache.Get()));
    CHECK(processor.Builds() == beforeOld + 1);
    CHECK(SameBytes(miss.sink.Bytes(), rebuilt.sink.Bytes()));

    // 머리는 맞고 물리 부분 크기가 다른 적중(마지막 부분 — 삼각형 byte 하나 뺌)은 미적중이다.
    NuggetCacheGetResult stored = nuggets.cache->GetSccMember(NuggetBucketMesh, key, scene.asset);
    REQUIRE(stored.status == NuggetStatus::Hit && stored.values.Size() >= 2);
    Array<NuggetValue> shortened(scene.allocator);
    for (const NuggetValue& value : stored.values) {
        NuggetValue copy(scene.allocator);
        copy.id = value.id;
        REQUIRE(copy.bytes.TryAppend(value.bytes.View()));
        REQUIRE(shortened.TryPushBack(Move(copy)));
    }

    REQUIRE(shortened[shortened.Size() - 1].bytes.TryPopBack());
    REQUIRE(nuggets.Replace(key, scene.asset, shortened));
    const uint64 beforeShort = processor.Builds();
    CookOut reshaped(scene.allocator);
    REQUIRE(scene.Cook(processor, reshaped, nuggets.cache.Get()));
    CHECK(processor.Builds() == beforeShort + 1);
    CHECK(SameBytes(miss.sink.Bytes(), reshaped.sink.Bytes()));

    // 지역 키: convex transform·convex bulk·lodForCollision·complex 삼각형 사용이 키를 바꾼다.
    auto keyAfter = [&](auto&& change) noexcept {
        CHECK(scene.Edit(change));
        CookOut changed(scene.allocator);
        CHECK(scene.Cook(processor, changed, nuggets.cache.Get()));
        return processor.LastNuggetKey();
    };
    const ContentHash moved = keyAfter([](StaticMesh& value) noexcept {
        value.simpleCollision.convexes[0].transform.translation.z += 1.0;
        return true;
    });
    CHECK(moved != key);
    const ContentHash swapped = keyAfter([](StaticMesh& value) noexcept {
        CollisionConvex& first = value.simpleCollision.convexes[0];
        const CollisionConvex& second = value.simpleCollision.convexes[1];
        first.vertices = second.vertices;
        first.indices = second.indices;
        return true;
    });
    CHECK(swapped != moved);
    const ContentHash lodKey = keyAfter([](StaticMesh& value) noexcept {
        value.lodForCollision = 1;
        return true;
    });
    CHECK(lodKey != swapped);
    const ContentHash sacKey = keyAfter([](StaticMesh& value) noexcept {
        value.complexity = CollisionComplexity::SimpleAsComplex;
        return true;
    });
    CHECK(sacKey != lodKey);
    // 아래 서버 프로파일 시험을 위해 complex 삼각형 사용을 되돌린다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.complexity = CollisionComplexity::Default;
        value.lodForCollision = 0;
        return true;
    }));

    // 장치 없는 프로파일: LOD stream은 비어도 삼각형 쿠킹 형상은 있다.
    scene.profile.graphicsBackends.Clear();
    CookOut server(scene.allocator);
    Loaded serverLoaded;
    REQUIRE(scene.Cook(processor, server));
    REQUIRE(scene.Load(server.sink.Bytes(), serverLoaded));
    const StaticMesh* serverMesh = scene.LoadedMesh(serverLoaded);
    REQUIRE(serverMesh != nullptr);
    CHECK(serverMesh->renderData.lods[0].data.IsEmpty());
    CHECK(!serverMesh->cookedCollision.triangles.IsEmpty() &&
          serverMesh->cookedCollision.triangles.hash == cooked.triangles.hash);
}

// PhysicsModule 7.1.30절 PH6e3c: 처리기 물리 설정. margin 두 값(쿠킹이 읽는 값)만 패키지 cookKey
// 조각(WriteSettingsKey)을 바꾸고 다른 물리 값은 바꾸지 않는다. margin을 바꾼 설정으로 쿠킹하면
// cookedCollision 형식이 그 margin이고(기본 형식과는 margin 비교로 다르다) hull byte가 그 설정으로
// Physics 쿠킹 API를 부른 결과와 같으며 지역 너겟 키가 기본 설정과 다르다. 검증이 거부하는 설정은
// InvalidArgument이고 값이 그대로다.
TEST(StaticMeshCook_ProjectPhysicsSettings) {
    CookScene scene;
    REQUIRE(scene.ready);
    Vec3d cube[8];
    CubeCorners(PhysicsCubeHalf, cube);
    REQUIRE(scene.Make(11, 1));
    REQUIRE(scene.AddConvex(Span<const Vec3d>(cube, 8), Transform::Identity()));

    const AssetIndexEntry& entry = scene.entry;
    const auto settingsKey = [&](const StaticMeshCookProcessor& processor) noexcept {
        NuggetKeyWriter writer;
        processor.WriteSettingsKey(writer, entry);
        auto finished = writer.Finish();
        CHECK(finished.IsOk());
        return finished ? finished.Value() : ContentHash{};
    };

    StaticMeshCookProcessor defaults;
    StaticMeshCookProcessor project;
    PhysicsSettings changed;
    changed.collisionMarginFraction = 0.08f;
    changed.collisionMarginMax = 2.0f;
    REQUIRE(project.SetPhysicsSettings(changed));
    CHECK(project.GetPhysicsSettings().collisionMarginFraction == changed.collisionMarginFraction);
    CHECK(settingsKey(defaults) != settingsKey(project));
    // margin 두 칸은 하나씩 바꿔도 키가 바뀐다(한 칸만 쓰는 회귀).
    StaticMeshCookProcessor fractionOnly;
    PhysicsSettings fraction;
    fraction.collisionMarginFraction = changed.collisionMarginFraction;
    REQUIRE(fractionOnly.SetPhysicsSettings(fraction));
    StaticMeshCookProcessor maxOnly;
    PhysicsSettings marginMax;
    marginMax.collisionMarginMax = changed.collisionMarginMax;
    REQUIRE(maxOnly.SetPhysicsSettings(marginMax));
    CHECK(settingsKey(defaults) != settingsKey(fractionOnly));
    CHECK(settingsKey(defaults) != settingsKey(maxOnly));
    CHECK(settingsKey(fractionOnly) != settingsKey(maxOnly));
    StaticMeshCookProcessor gravity;
    PhysicsSettings otherValue;
    otherValue.defaultGravityZ = -490.0f;
    REQUIRE(gravity.SetPhysicsSettings(otherValue));
    CHECK(settingsKey(defaults) == settingsKey(gravity));

    // 무효 설정은 거부하고 앞 값을 둔다.
    PhysicsSettings invalid = changed;
    invalid.collisionMarginMax = -1.0f;
    const auto rejected = project.SetPhysicsSettings(invalid);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(project.GetPhysicsSettings().collisionMarginMax == changed.collisionMarginMax);

    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, project, out, loaded);
    REQUIRE(mesh != nullptr);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(package != nullptr);
    const StaticMeshCookedCollision& cooked = mesh->cookedCollision;
    REQUIRE(cooked.IsPresent() && cooked.convexes.Size() == 1 && !cooked.convexes[0].IsEmpty());
    CHECK(cooked.format.collisionMarginFraction == changed.collisionMarginFraction);
    CHECK(cooked.format.collisionMarginMax == changed.collisionMarginMax);
    const PhysicsSettings base;
    const CookedShapeFormat baseFormat =
        CurrentCookedShapeFormat(base.collisionMarginFraction, base.collisionMarginMax);
    CHECK(CookedShapeFormatMismatch(cooked.format, baseFormat, true) != nullptr);
    CookedShape expectedHull(scene.allocator);
    REQUIRE(CookConvexShape(Span<const Vec3d>(cube, 8), changed, expectedHull));
    auto hullBytes = package->BulkBytes(cooked.convexes[0]);
    REQUIRE(hullBytes);
    CHECK(SameBytes(hullBytes.Value(), expectedHull.bytes.View()));

    // 지역 너겟 키: 같은 메시도 margin이 다르면 다른 키다.
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-project-physics");
    REQUIRE(nuggets.ready);
    CookOut defaultCook(scene.allocator);
    REQUIRE(scene.Cook(defaults, defaultCook, nuggets.cache.Get()));
    CookOut projectCook(scene.allocator);
    REQUIRE(scene.Cook(project, projectCook, nuggets.cache.Get()));
    CHECK(defaults.LastNuggetKey() != project.LastNuggetKey());
    CHECK(!SameBytes(defaultCook.sink.Bytes(), projectCook.sink.Bytes()));
    CookOut fractionCook(scene.allocator);
    REQUIRE(scene.Cook(fractionOnly, fractionCook, nuggets.cache.Get()));
    CookOut maxCook(scene.allocator);
    REQUIRE(scene.Cook(maxOnly, maxCook, nuggets.cache.Get()));
    CHECK(fractionOnly.LastNuggetKey() != defaults.LastNuggetKey());
    CHECK(maxOnly.LastNuggetKey() != defaults.LastNuggetKey());
    CHECK(fractionOnly.LastNuggetKey() != maxOnly.LastNuggetKey());
}

// PhysicsModule 7.1.30절 PH6e3c 제품 등록 경로(ConfigureStaticMeshCookPhysics): 호스트 설정 문맥의
// PhysicsSettings(Project 층 대입)가 처리기에 간다. 문맥이 null(설정 부팅 실패)이면
// InvalidArgument, PhysicsSettings가 등록되지 않은 문맥이면 NotFound이고(기본값으로 굽지 않는다 —
// Error 로그), 검증 hook이 거부하는 값은 설정 층이 받지 않는다.
TEST(StaticMeshCook_ConfigurePhysicsFromSettings) {
    SystemAllocator system;
    StaticMeshCookProcessor processor;
    const auto nullFailed = ConfigureStaticMeshCookPhysics(processor, nullptr);
    CHECK(!nullFailed && nullFailed.Error() == ErrorCode::InvalidArgument);

    {
        TypeRegistry types(system);
        NamePool names(system);
        RegistryOptions options;
        options.names = &names;
        ObjectRegistry objects(system, types, {0x4d434650, 1}, options);
        REQUIRE(names.Initialize());
        {
            config::ConfigContext bare(system, objects, config::ConfigContextOptions{});
            REQUIRE(bare.Initialize());
            const auto missing = ConfigureStaticMeshCookPhysics(processor, &bare);
            CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    HostSettings settings(system);
    HostSettingsOptions hostOptions;
    hostOptions.modules = &test::ProcessModules();
    REQUIRE(settings.Initialize(hostOptions));
    REQUIRE(settings.CompleteStartup());
    config::ConfigContext& context = settings.Context();
    REQUIRE(context.AddAssignment(config::ConfigLayer::Project, "Test",
                                  "Engine.Physics.collisionMarginFraction", "0.08"));
    REQUIRE(context.Sync());
    REQUIRE(ConfigureStaticMeshCookPhysics(processor, &context));
    CHECK(processor.GetPhysicsSettings().collisionMarginFraction == 0.08f);

    // 설정 층은 검증 hook이 거부하는 값을 받지 않는다(처리기 검증 거부는 SetPhysicsSettings 시험).
    const auto rejected = context.AddAssignment(config::ConfigLayer::Project, "Test",
                                                "Engine.Physics.collisionMarginMax", "-1");
    CHECK(!rejected);
    REQUIRE(context.Sync());
    REQUIRE(ConfigureStaticMeshCookPhysics(processor, &context));
    CHECK(processor.GetPhysicsSettings().collisionMarginFraction == 0.08f);
}

// PhysicsModule 7.1.30절 PH6e3b: SimpleAsComplex에 단순 형상이 있으면 삼각형을 굽지 않는다(실행
// 중이 쓰지 않는다 — UE GetCookInfo) — 삼각형 ref가 비고 삼각형 경고가 없다. 무효 convex
// transform은 InvalidSetting 경고이고 단위 transform으로 굽는다(적중도 같은 경고).
TEST(StaticMeshCook_PhysicsSkipsAndTransformWarning) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(12, 1));
    Vec3d cube[8];
    CubeCorners(PhysicsCubeHalf, cube);
    Transform broken = Transform::Identity();
    broken.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
    REQUIRE(scene.AddConvex(Span<const Vec3d>(cube, 8), broken));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.complexity = CollisionComplexity::SimpleAsComplex;
        return true;
    }));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-physics-skip");
    REQUIRE(nuggets.ready);
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    const CookOut* outs[] = {&miss, &hit};
    for (const CookOut* out : outs) {
        CHECK(CountWarnings(*out, AssetDiagnosticCode::InvalidSetting) == 1);
        CHECK(CountWarnings(*out, AssetDiagnosticCode::InvalidSource) == 0);
    }

    Loaded loaded;
    REQUIRE(scene.Load(miss.sink.Bytes(), loaded));
    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr);
    const StaticMeshCookedCollision& cooked = mesh->cookedCollision;
    REQUIRE(cooked.IsPresent() && cooked.convexes.Size() == 1 && !cooked.convexes[0].IsEmpty());
    CHECK(cooked.triangles.IsEmpty());
    // 단위 transform으로 구운 점이다.
    const PhysicsSettings settings;
    CookedShape expected(scene.allocator);
    REQUIRE(CookConvexShape(Span<const Vec3d>(cube, 8), settings, expected));
    auto bytes = package->BulkBytes(cooked.convexes[0]);
    REQUIRE(bytes);
    CHECK(SameBytes(bytes.Value(), expected.bytes.View()));
}

namespace {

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

// 쿠킹 패키지의 삼각형 쿠킹 byte다(없으면 빈 배열).
Array<uint8> CookedTriangleBytes(CookScene& scene, Span<const uint8> package) noexcept {
    Array<uint8> bytes(scene.allocator);
    Loaded loaded;
    if (!scene.Load(package, loaded)) {
        return bytes;
    }

    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* owner = scene.LoadedPackage(loaded);
    if (mesh == nullptr || owner == nullptr || mesh->cookedCollision.triangles.IsEmpty()) {
        return bytes;
    }

    auto read = owner->BulkBytes(mesh->cookedCollision.triangles);
    if (read) {
        (void)bytes.TryAppend(read.Value());
    }

    return bytes;
}

// 이 메시 쿠킹 LOD 0의 삼각형을 scale배 한 Physics 쿠킹 byte다(대상 메시 = 같은 사각형의 buildScale
// 배 — 2의 거듭제곱 scale이라 float 곱이 정확하다).
Array<uint8> ScaledTriangleBytes(CookScene& scene, Span<const uint8> package,
                                 double scale) noexcept {
    Array<uint8> bytes(scene.allocator);
    Loaded loaded;
    if (!scene.Load(package, loaded)) {
        return bytes;
    }

    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* owner = scene.LoadedPackage(loaded);
    if (mesh == nullptr || owner == nullptr || mesh->renderData.lods.IsEmpty()) {
        return bytes;
    }

    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    auto data = owner->BulkBytes(lod.data);
    Array<Vec3d> vertices(scene.allocator);
    Array<uint32> indices(scene.allocator);
    if (!data || !ExtractStaticMeshCollisionTriangles(lod, data.Value(), vertices, indices)) {
        return bytes;
    }

    for (Vec3d& vertex : vertices) {
        vertex = vertex * scale;
    }

    const PhysicsSettings settings;
    CookedShape shape(scene.allocator);
    if (CookTriangleMeshShape(vertices.View(), indices.View(), settings, shape)) {
        bytes = Move(shape.bytes);
    }

    return bytes;
}

constexpr double ComplexLod0Scale = 2.0;
constexpr double ComplexLod1Scale = 4.0;

} // namespace

// 빈 메시(원본 LOD 0개 — 5.5.2절 5): 쿠킹 LOD 없이 성공하고 EmptyMesh 경고 하나다. 단순 충돌은
// 그대로 쿠킹한다. 적중도 같은 byte·같은 경고이고, LOD가 생기면 키가 바뀐다. 다른 메시의 complex
// 충돌 원천으로는 쓸 수 없다(InvalidSource, related = 빈 메시).
TEST(StaticMeshCook_EmptyMesh) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    REQUIRE(scene.Make(23, 0));
    // LOD가 없으면 라이트맵 설정을 조정하지 않는다(경고가 하나로 남는다).
    constexpr int32 LightmapChannel = 3;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.lightMapCoordinateIndex = LightmapChannel;
        return true;
    }));
    const Vec3d corners[] = {Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, -10.0, -10.0),
                             Vec3d(0.0, 10.0, -10.0), Vec3d(0.0, 0.0, 10.0)};
    REQUIRE(scene.AddConvex(Span<const Vec3d>(corners, 4), Transform::Identity()));
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(processor.Builds() == 0 && mesh->renderData.lods.IsEmpty());
    CHECK(mesh->renderData.box.min == Vec3d::Zero() && mesh->renderData.box.max == Vec3d::Zero());
    CHECK(mesh->renderData.sphereRadius == 0.0);
    CHECK(mesh->lightMapCoordinateIndex == LightmapChannel);
    CHECK(out.warnings.Size() == 1 && CountWarnings(out, AssetDiagnosticCode::EmptyMesh) == 1);
    REQUIRE(mesh->cookedCollision.IsPresent() && mesh->cookedCollision.convexes.Size() == 1);
    CHECK(!mesh->cookedCollision.convexes[0].IsEmpty() &&
          mesh->cookedCollision.triangles.IsEmpty());

    NuggetScene nuggets(scene.allocator, "static-mesh-cook-empty");
    REQUIRE(nuggets.ready);
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    const ContentHash emptyKey = processor.LastNuggetKey();
    for (const bool verify : {false, true}) {
        CookOut hit(scene.allocator);
        REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get(), verify));
        CHECK(SameBytes(hit.sink.Bytes(), miss.sink.Bytes()));
        CHECK(hit.warnings.Size() == 1 && CountWarnings(hit, AssetDiagnosticCode::EmptyMesh) == 1);
    }

    CHECK(processor.LastNuggetKey() == emptyKey);
    REQUIRE(scene.Make(23, 1));
    CookOut filled(scene.allocator);
    REQUIRE(scene.Cook(processor, filled, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != emptyKey);
    CHECK(CountWarnings(filled, AssetDiagnosticCode::EmptyMesh) == 0);

    REQUIRE(scene.MakeOther(24, Span<const double>{}));
    REQUIRE(scene.SetComplex(scene.otherMesh));
    SceneDependencies dependencies(scene);
    CookOut complex(scene.allocator);
    CHECK(!scene.Cook(processor, complex, nullptr, false, &dependencies));
    CHECK(complex.failure.code == AssetDiagnosticCode::InvalidSource &&
          complex.failure.related == scene.otherAsset);
}

// PhysicsModule 7.1.30절 PH6e5a(UE ComplexCollisionMesh): 다른 패키지 메시를 가리키면 쿠킹 삼각형은
// 그 메시 충돌 LOD의 삼각형이다(buildScale 2 — 이 메시 LOD가 아니다). 대상의 lodForCollision을
// 따른다(LOD 1 — scale 4). 대상 빌드 설정·lodForCollision을 바꾸면 지역 키가 바뀌고, 적중은 대상을
// 다시 빌드하지 않으며 verify가 통과한다. dependencies가 없으면 MissingDependency(related = 대상
// 패키지), complex 삼각형을 쓰지 않는 메시는 대상을 풀지 않는다. 같은 패키지의 다른 메시는 이
// 패키지 bulk로 읽고, 자기 참조는 이 메시 LOD다.
TEST(StaticMeshCook_ComplexCollisionMesh) {
    CookScene scene;
    REQUIRE(scene.ready);
    StaticMeshCookProcessor processor;
    const double scales[] = {ComplexLod0Scale, ComplexLod1Scale};
    REQUIRE(scene.MakeOther(21, Span<const double>(scales, 2)));
    REQUIRE(scene.Make(20, 1));
    CookOut own(scene.allocator);
    REQUIRE(scene.Cook(processor, own));
    const Array<uint8> ownTriangles = CookedTriangleBytes(scene, own.sink.Bytes());
    REQUIRE(!ownTriangles.IsEmpty());

    REQUIRE(scene.SetComplex(scene.otherMesh));
    CookOut missing(scene.allocator);
    CHECK(!scene.Cook(processor, missing));
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency &&
          missing.failure.related == scene.otherAsset);

    SceneDependencies dependencies(scene);
    CookOut complex(scene.allocator);
    REQUIRE(scene.Cook(processor, complex, nullptr, false, &dependencies));
    CHECK(dependencies.opens == 1);
    // complex 충돌 빌드는 라이트맵 UV를 만들지 않는다: UV 없는 대상 메시의 배치 실패 경고가 이
    // 메시 쿠킹에 섞이지 않는다(Docs/Design/Ignis 14.7.2절).
    CHECK(CountWarnings(complex, AssetDiagnosticCode::LightmapUvPackFailed) ==
          CountWarnings(own, AssetDiagnosticCode::LightmapUvPackFailed));
    const Array<uint8> complexTriangles = CookedTriangleBytes(scene, complex.sink.Bytes());
    const Array<uint8> expected0 = ScaledTriangleBytes(scene, own.sink.Bytes(), ComplexLod0Scale);
    REQUIRE(!complexTriangles.IsEmpty() && !expected0.IsEmpty());
    CHECK(SameBytes(complexTriangles.View(), expected0.View()));
    CHECK(!SameBytes(complexTriangles.View(), ownTriangles.View()));
    CHECK(scene.EditorUntouched());

    // 대상 lodForCollision 1(scale 4).
    REQUIRE(scene.EditOther([](StaticMesh& value) noexcept {
        value.lodForCollision = 1;
        return true;
    }));
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nullptr, false, &dependencies));
    const Array<uint8> expected1 = ScaledTriangleBytes(scene, own.sink.Bytes(), ComplexLod1Scale);
    CHECK(SameBytes(CookedTriangleBytes(scene, second.sink.Bytes()).View(), expected1.View()));

    // 지역 키: 대상 빌드 설정이 키를 바꾼다.
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-complex");
    REQUIRE(nuggets.ready);
    CookOut keyed(scene.allocator);
    REQUIRE(scene.Cook(processor, keyed, nuggets.cache.Get(), false, &dependencies));
    const ContentHash before = processor.LastNuggetKey();
    REQUIRE(scene.EditOther([](StaticMesh& value) noexcept {
        value.sourceLods[1].build.useFullPrecisionUVs = true;
        return true;
    }));
    CookOut rekeyed(scene.allocator);
    REQUIRE(scene.Cook(processor, rekeyed, nuggets.cache.Get(), false, &dependencies));
    const ContentHash settingKey = processor.LastNuggetKey();
    CHECK(settingKey != before);
    // 적중: 대상도 다시 빌드하지 않고 같은 패키지다. verify도 통과한다.
    const uint64 builds = processor.Builds();
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get(), false, &dependencies));
    CHECK(processor.Builds() == builds);
    CHECK(SameBytes(hit.sink.Bytes(), rekeyed.sink.Bytes()));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true, &dependencies));
    // 대상 lodForCollision도 키를 바꾼다.
    REQUIRE(scene.EditOther([](StaticMesh& value) noexcept {
        value.lodForCollision = 0;
        return true;
    }));
    CookOut lodKeyed(scene.allocator);
    REQUIRE(scene.Cook(processor, lodKeyed, nuggets.cache.Get(), false, &dependencies));
    CHECK(processor.LastNuggetKey() != settingKey);

    // complex 삼각형을 쓰지 않는 메시(SimpleAsComplex + 상자)는 대상을 풀지 않는다 — 의존 없이
    // 성공하고 삼각형 ref가 없다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.complexity = CollisionComplexity::SimpleAsComplex;
        CollisionBox box;
        box.size = Vec3d(1.0, 1.0, 1.0);
        return value.simpleCollision.boxes.TryPushBack(box).IsOk();
    }));
    CookOut simple(scene.allocator);
    REQUIRE(scene.Cook(processor, simple));
    CHECK(CookedTriangleBytes(scene, simple.sink.Bytes()).IsEmpty());
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.complexity = CollisionComplexity::Default;
        value.simpleCollision.boxes.Clear();
        return true;
    }));

    // 같은 패키지의 다른 메시는 이 패키지 bulk로 읽는다(의존 없이 — buildScale 2).
    const ObjectHandle sibling = scene.MakeSibling(ComplexLod0Scale);
    REQUIRE(!sibling.IsNull() && scene.SetComplex(sibling));
    CookOut sameFile(scene.allocator);
    REQUIRE(scene.Cook(processor, sameFile));
    CHECK(SameBytes(CookedTriangleBytes(scene, sameFile.sink.Bytes()).View(), expected0.View()));

    // 자기 참조는 이 메시 LOD다(의존 없이).
    REQUIRE(scene.SetComplex(scene.mesh));
    CookOut self(scene.allocator);
    REQUIRE(scene.Cook(processor, self));
    CHECK(SameBytes(CookedTriangleBytes(scene, self.sink.Bytes()).View(), ownTriangles.View()));
}

} // namespace static_mesh_cook_tests_file
