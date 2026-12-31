#include "MeshCookNuggetScene.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <Config/ConfigContext.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <HostConfig/HostSettings.h>
#include <Mesh/MeshBuildSettings.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsShapeCook.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBody.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// physics asset 쿠킹 처리기 시험이다(Docs/Design/PhysicsModule 9.9.3절 PH9e4): body 순·convex 순
// 쿠킹 hull과 빈 ref·거부 경고 위치, 무효 transform 경고, 장치 없는 프로파일, 프로젝트 margin·형식
// cookKey(정적 메시와 같은 키), 점 bulk 손상·대상 타입 실패, 에디터 객체 되돌리기, 설정 문맥 전달과
// 처리기 등록, 너겟 캐시(PH9e4b — 적중·verify·손상 적중·키 입력).
namespace rocks::test::physics_asset_cook_tests_file {

using mesh_cook_nugget_test::NuggetScene;

namespace {

// 반폭 half 정육면체 점 여덟이다.
void Corners(double half, Vec3d (&out)[8]) noexcept {
    for (int corner = 0; corner < 8; ++corner) {
        out[corner] = Vec3d((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                            (corner & 4) != 0 ? half : -half);
    }
}

constexpr double CubeHalf = 10.0;
constexpr float SphereRadius = 5.0f;
// 원본 bulk에 없는 bulk 번호다(점 bulk 손상).
constexpr uint32 MissingBulkId = 9999;
constexpr uint64 MissingBulkBytes = 96;
// 프로젝트 margin 값이다(기본과 다르다).
constexpr float ProjectMarginFraction = 0.08f;
constexpr float ProjectMarginMax = 2.0f;

bool Same(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

AssetId PhysicsId(uint64 seed) noexcept {
    return AssetId{Guid{0x5048595343000000ull, seed}};
}

struct CookOut {
    explicit CookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

usize CountWarnings(const CookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == code && warning.warning ? 1 : 0;
    }

    return count;
}

// code 경고 하나의 setting이다(없으면 최댓값).
uint32 WarningSetting(const CookOut& out, AssetDiagnosticCode code) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.code == code && warning.warning) {
            return warning.setting;
        }
    }

    return NumericLimits<uint32>::Max();
}

// 타입을 등록한 패키지 정책 Registry 둘(에디터·쿠킹 로드)과 에디터 physics asset 패키지 하나다.
struct PhysicsCookScene {
    explicit PhysicsCookScene(StringView backend = "D3D12") noexcept
        : types(allocator), registration(types, allocator), names(allocator), sourceBulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() &&
                RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x50485943ull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x50485943ull, 2}, options);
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

    ~PhysicsCookScene() noexcept {
        loadedRoot.Reset();
        package.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext Access() const noexcept {
        return editor->OwnerAccess();
    }

    // 새 에디터 패키지 id에 빈 physics asset을 만든다.
    bool Make(uint64 id) noexcept {
        package.Reset();
        asset = PhysicsId(id);
        auto made = NewPackage(*editor, Access(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<PhysicsAsset>(Access(), TypeIdOf<PhysicsAsset>(),
                                                       package.Handle(), "");
        if (!created) {
            return false;
        }

        handle = created.Value().Handle();
        return true;
    }

    // 새 에디터 패키지 id에 physics asset이 아닌 대표 에셋(물리 재질)을 만든다.
    bool MakeOtherType(uint64 id) noexcept {
        package.Reset();
        asset = PhysicsId(id);
        auto made = NewPackage(*editor, Access(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        return static_cast<bool>(editor->NewObject<PhysicalMaterial>(
            Access(), TypeIdOf<PhysicalMaterial>(), package.Handle(), ""));
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<PhysicsAsset>(Access(), handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 뼈 bone의 body를 더한다.
    bool AddBody(StringView bone) noexcept {
        auto name = names.TryIntern(bone);
        return name && Edit([&](PhysicsAsset& value) noexcept {
                   auto added = editor->AddElement(Access(), handle, value.bodies);
                   if (!added) {
                       return false;
                   }

                   value.bodies[added.Value()].boneName = name.Value();
                   return true;
               });
    }

    bool AddSphere(usize body) noexcept {
        CollisionSphere sphere;
        sphere.radius = SphereRadius;
        return Edit([&](PhysicsAsset& value) noexcept {
            return value.bodies[body].geometry.spheres.TryPushBack(sphere).IsOk();
        });
    }

    // body에 convex를 더한다(점은 원본 bulk).
    bool AddConvex(usize body, Span<const Vec3d> points, const Transform& transform) noexcept {
        ConvexGeometry geometry(allocator);
        if (!geometry.vertices.TryAppend(points)) {
            return false;
        }

        CollisionConvex convex;
        convex.transform = transform;
        if (!StoreConvexGeometry(geometry, sourceBulk, convex)) {
            return false;
        }

        return Edit([&](PhysicsAsset& value) noexcept {
            return value.bodies[body].geometry.convexes.TryPushBack(convex).IsOk();
        });
    }

    // body에 원본 bulk에 없는 점 bulk를 가리키는 convex를 더한다(점 bulk 손상).
    bool AddMissingConvex(usize body) noexcept {
        CollisionConvex convex;
        convex.vertices.bulkId = MissingBulkId;
        convex.vertices.rawBytes = MissingBulkBytes;
        return Edit([&](PhysicsAsset& value) noexcept {
            return value.bodies[body].geometry.convexes.TryPushBack(convex).IsOk();
        });
    }

    // 에디터 객체에 쿠킹 값이 없는지다(되돌림).
    bool Untouched() noexcept {
        return Edit([](PhysicsAsset& value) noexcept {
            if (value.HasCookedCollision()) {
                return false;
            }

            for (usize index = 0; index < value.bodies.Size(); ++index) {
                if (!value.bodies[index].cookedConvexes.IsEmpty()) {
                    return false;
                }
            }

            return true;
        });
    }

    // nuggets가 있으면 너겟 캐시를 쓰고, verify면 적중도 다시 굽는다.
    Result<void> Cook(const PhysicsAssetCookProcessor& processor, CookOut& out,
                      NuggetCache* nuggets = nullptr, bool verify = false) noexcept {
        entry.id = asset;
        CookContext context;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = Access();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    // 쿠킹 byte를 쿠킹 Registry로 읽는다.
    bool Load(Span<const uint8> bytes) noexcept {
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

        loadedRoot = Move(roots[0]);
        loadedPackage = handles[0];
        auto child = cooked->FindChild(cooked->OwnerAccess(), loadedPackage, "");
        loadedAsset = child ? child.Value() : ObjectHandle{};
        return !loadedAsset.IsNull();
    }

    const PhysicsAsset* Loaded() noexcept {
        auto borrowed = cooked->Resolve<PhysicsAsset>(cooked->OwnerAccess(), loadedAsset);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    const Package* LoadedPackage() noexcept {
        auto borrowed = cooked->Resolve<Package>(cooked->OwnerAccess(), loadedPackage);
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
    ObjectHandle handle{};
    AssetId asset{};
    MemoryBulkSource sourceBulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    RootRef<Object> loadedRoot;
    ObjectHandle loadedPackage{};
    ObjectHandle loadedAsset{};
    bool ready = false;
};

// 너겟 값 values를 복사하되 change(차례, byte)로 고친다(손상·내용만 다른 적중 만들기).
template <class Change>
bool CopyValues(Allocator& allocator, const Array<NuggetValue>& values, Array<NuggetValue>& out,
                Change&& change) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        NuggetValue copy(allocator);
        copy.id = values[index].id;
        if (!copy.bytes.TryAppend(values[index].bytes.View())) {
            return false;
        }

        change(index, copy.bytes);
        if (!out.TryPushBack(Move(copy))) {
            return false;
        }
    }

    return true;
}

// 같은 점·설정으로 쿠킹 API가 만든 hull과 ref의 byte·해시가 같은지다.
bool MatchesHull(const Package& package, const BulkDataRef& ref, Span<const Vec3d> points,
                 const PhysicsSettings& settings, Allocator& allocator) noexcept {
    CookedShape expected(allocator);
    if (!CookConvexShape(points, settings, expected)) {
        return false;
    }

    auto bytes = package.BulkBytes(ref);
    return bytes && Same(bytes.Value(), expected.bytes.View()) && ref.hash == expected.hash;
}

// 정육면체 convex·구·(정육면체 convex·한 점에 모인 convex) body 셋을 만든다.
bool FillThreeBodies(PhysicsCookScene& scene, const Vec3d (&cube)[8]) noexcept {
    const Vec3d collapsed[4] = {Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 1.0),
                                Vec3d(1.0, 1.0, 1.0)};
    return scene.AddBody("pelvis") && scene.AddBody("spine") && scene.AddBody("head") &&
           scene.AddConvex(0, Span<const Vec3d>(cube, 8), Transform::Identity()) &&
           scene.AddSphere(1) &&
           scene.AddConvex(2, Span<const Vec3d>(cube, 8), Transform::Identity()) &&
           scene.AddConvex(2, Span<const Vec3d>(collapsed, 4), Transform::Identity());
}

} // namespace

// 9.9.3절 PH9e4: body 셋(정육면체 convex, 구, 정육면체 convex·한 점에 모인 convex)을 쿠킹하면
// 형식이 설정 값, ref는 [있음]·[]·[있음, 빔], 거부 경고는 하나이고 위치는 (2 << 16) | 1이다(body
// 안 번호나 에셋 전체 순번이 아니다). byte·해시는 같은 점을 쿠킹 API에 준 결과다. 로드한 에셋은
// 검증을 통과하고 에디터 객체는 되돌려진다. 장치 없는 프로파일도 hull을 굽는다.
TEST(PhysicsAssetCook_CookedHulls) {
    Vec3d cube[8];
    Corners(CubeHalf, cube);
    const StringView backends[] = {"D3D12", ""};
    for (const StringView backend : backends) {
        PhysicsCookScene scene(backend);
        REQUIRE(scene.ready);
        REQUIRE(scene.Make(1));
        REQUIRE(FillThreeBodies(scene, cube));
        PhysicsAssetCookProcessor processor;
        CookOut out(scene.allocator);
        REQUIRE(scene.Cook(processor, out));
        CHECK(scene.Untouched());
        CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSource) == 1);
        CHECK(WarningSetting(out, AssetDiagnosticCode::InvalidSource) ==
              PhysicsAssetCookSetting(2, 1));
        CHECK(PhysicsAssetCookSetting(2, 1) == ((2u << PhysicsAssetCookBodyShift) | 1u));
        CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSetting) == 0);

        REQUIRE(scene.Load(out.sink.Bytes()));
        const PhysicsAsset* asset = scene.Loaded();
        const Package* package = scene.LoadedPackage();
        REQUIRE(asset != nullptr && package != nullptr);
        CHECK(ValidatePhysicsAsset(*asset, *package, scene.allocator));
        const PhysicsSettings defaults;
        const CookedShapeFormat format =
            CurrentCookedShapeFormat(defaults.collisionMarginFraction, defaults.collisionMarginMax);
        REQUIRE(asset->HasCookedCollision());
        CHECK(CookedShapeFormatMismatch(asset->cookedFormat, format, true) == nullptr);
        REQUIRE(asset->bodies.Size() == 3u);
        const Array<BulkDataRef>& pelvis = asset->bodies[0].cookedConvexes;
        const Array<BulkDataRef>& head = asset->bodies[2].cookedConvexes;
        REQUIRE(pelvis.Size() == 1u && head.Size() == 2u);
        CHECK(asset->bodies[1].cookedConvexes.IsEmpty());
        CHECK(MatchesHull(*package, pelvis[0], Span<const Vec3d>(cube, 8), defaults,
                          scene.allocator));
        CHECK(
            MatchesHull(*package, head[0], Span<const Vec3d>(cube, 8), defaults, scene.allocator));
        CHECK(head[1].IsEmpty());
    }
}

// 9.9.3절 PH9e4: 무효 convex transform(정규화되지 않은 회전)은 InvalidSetting 경고(그 body 위치)와
// 단위 transform으로 구운 byte다. 프로젝트 margin으로 쿠킹하면 형식·byte가 그 margin이다.
TEST(PhysicsAssetCook_TransformWarningAndMargin) {
    Vec3d cube[8];
    Corners(CubeHalf, cube);
    PhysicsCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(2));
    Transform broken = Transform::Identity();
    broken.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
    REQUIRE(scene.AddBody("pelvis") && scene.AddBody("spine") && scene.AddSphere(0));
    REQUIRE(scene.AddConvex(1, Span<const Vec3d>(cube, 8), broken));

    PhysicsAssetCookProcessor processor;
    CookOut out(scene.allocator);
    REQUIRE(scene.Cook(processor, out));
    CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSetting) == 1);
    CHECK(WarningSetting(out, AssetDiagnosticCode::InvalidSetting) ==
          PhysicsAssetCookSetting(1, 0));
    REQUIRE(scene.Load(out.sink.Bytes()));
    const PhysicsAsset* asset = scene.Loaded();
    const Package* package = scene.LoadedPackage();
    REQUIRE(asset != nullptr && package != nullptr);
    REQUIRE(asset->bodies.Size() == 2u && asset->bodies[1].cookedConvexes.Size() == 1u);
    const PhysicsSettings defaults;
    CHECK(MatchesHull(*package, asset->bodies[1].cookedConvexes[0], Span<const Vec3d>(cube, 8),
                      defaults, scene.allocator));

    PhysicsAssetCookProcessor project;
    PhysicsSettings changed;
    changed.collisionMarginFraction = ProjectMarginFraction;
    changed.collisionMarginMax = ProjectMarginMax;
    REQUIRE(project.SetPhysicsSettings(changed));
    CookOut projectOut(scene.allocator);
    REQUIRE(scene.Cook(project, projectOut));
    REQUIRE(scene.Load(projectOut.sink.Bytes()));
    asset = scene.Loaded();
    package = scene.LoadedPackage();
    REQUIRE(asset != nullptr && package != nullptr);
    CHECK(asset->cookedFormat.collisionMarginFraction == ProjectMarginFraction);
    CHECK(asset->cookedFormat.collisionMarginMax == ProjectMarginMax);
    REQUIRE(asset->bodies[1].cookedConvexes.Size() == 1u);
    CHECK(MatchesHull(*package, asset->bodies[1].cookedConvexes[0], Span<const Vec3d>(cube, 8),
                      changed, scene.allocator));
    CHECK(!MatchesHull(*package, asset->bodies[1].cookedConvexes[0], Span<const Vec3d>(cube, 8),
                       defaults, scene.allocator));
}

// 9.9.3절 PH9e4: cookKey는 쿠킹 형상 형식 전체(판·commit·patch·schema·축·단위·margin)다. 정적
// 메시 처리기는 여기에 빌드 규칙의 버전들을 더한다. margin 두 칸은 각각 키를 바꾸고 다른 물리 값은
// 바꾸지 않는다. 무효 설정은 거부하고 앞 값을 둔다.
TEST(PhysicsAssetCook_SettingsKeyIsCookedFormat) {
    SystemAllocator allocator;
    AssetIndexEntry entry(allocator);
    const auto keyOf = [&entry](const CookProcessor& processor) noexcept {
        NuggetKeyWriter writer;
        processor.WriteSettingsKey(writer, entry);
        auto finished = writer.Finish();
        CHECK(finished.IsOk());
        return finished ? finished.Value() : ContentHash{};
    };
    const auto expectedKey = [](const PhysicsSettings& settings) noexcept {
        const CookedShapeFormat format =
            CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
        NuggetKeyWriter writer;
        writer.WriteU64(format.libraryVersion);
        writer.WriteU64(format.libraryCommit);
        writer.WriteU32(format.libraryPatch);
        writer.WriteU32(format.schema);
        writer.WriteU32(format.axisMapping);
        writer.WriteU32(format.unitConversion);
        writer.WriteF32(format.collisionMarginFraction);
        writer.WriteF32(format.collisionMarginMax);
        auto finished = writer.Finish();
        CHECK(finished.IsOk());
        return finished ? finished.Value() : ContentHash{};
    };

    PhysicsAssetCookProcessor defaults;
    StaticMeshCookProcessor meshDefaults;
    const PhysicsSettings base;
    CHECK(keyOf(defaults) == expectedKey(base));

    PhysicsSettings fraction;
    fraction.collisionMarginFraction = ProjectMarginFraction;
    StaticMeshCookProcessor meshFraction;
    REQUIRE(meshFraction.SetPhysicsSettings(fraction));
    CHECK(keyOf(meshDefaults) != keyOf(meshFraction));
    CHECK(keyOf(meshDefaults) != keyOf(defaults));
    PhysicsAssetCookProcessor fractionOnly;
    REQUIRE(fractionOnly.SetPhysicsSettings(fraction));
    PhysicsSettings marginMax;
    marginMax.collisionMarginMax = ProjectMarginMax;
    PhysicsAssetCookProcessor maxOnly;
    REQUIRE(maxOnly.SetPhysicsSettings(marginMax));
    CHECK(keyOf(fractionOnly) == expectedKey(fraction));
    CHECK(keyOf(defaults) != keyOf(fractionOnly));
    CHECK(keyOf(defaults) != keyOf(maxOnly));
    CHECK(keyOf(fractionOnly) != keyOf(maxOnly));
    PhysicsSettings gravity;
    gravity.defaultGravityZ = -490.0f;
    PhysicsAssetCookProcessor gravityOnly;
    REQUIRE(gravityOnly.SetPhysicsSettings(gravity));
    CHECK(keyOf(defaults) == keyOf(gravityOnly));

    PhysicsSettings invalid = fraction;
    invalid.collisionMarginMax = -1.0f;
    const auto rejected = fractionOnly.SetPhysicsSettings(invalid);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(fractionOnly.GetPhysicsSettings().collisionMarginMax == base.collisionMarginMax);
}

// 9.9.3절 PH9e4: 뒤 body의 점 bulk를 못 읽으면 쿠킹 실패(InvalidSource, detail = 그 body 위치)이고
// 에디터 객체는 되돌려진다. physics asset이 아닌 대상은 TypeMismatch, body 수 상한 초과는
// InvalidSource다.
TEST(PhysicsAssetCook_Failures) {
    Vec3d cube[8];
    Corners(CubeHalf, cube);
    PhysicsCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(3));
    REQUIRE(scene.AddBody("pelvis") && scene.AddBody("spine"));
    REQUIRE(scene.AddConvex(0, Span<const Vec3d>(cube, 8), Transform::Identity()));
    REQUIRE(scene.AddMissingConvex(1));
    PhysicsAssetCookProcessor processor;
    CookOut out(scene.allocator);
    const auto failed = scene.Cook(processor, out);
    CHECK(!failed);
    CHECK(out.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(out.failure.detail == PhysicsAssetCookSetting(1, 0));
    CHECK(scene.Untouched());
    CHECK(out.sink.Bytes().IsEmpty());

    REQUIRE(scene.MakeOtherType(4));
    CookOut other(scene.allocator);
    const auto mismatched = scene.Cook(processor, other);
    CHECK(!mismatched && mismatched.Error() == ErrorCode::TypeMismatch);
    CHECK(other.failure.code == AssetDiagnosticCode::TypeMismatch);

    // body 수 상한을 넘으면 점을 읽기 전에 실패한다(InvalidSource, detail = body 수).
    REQUIRE(scene.Make(5));
    for (uint32 body = 0; body <= PhysicsAssetMaxBodies; ++body) {
        REQUIRE(scene.AddBody("bone"));
    }

    CookOut many(scene.allocator);
    const auto tooMany = scene.Cook(processor, many);
    CHECK(!tooMany && tooMany.Error() == ErrorCode::InvalidArgument);
    CHECK(many.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(many.failure.detail == PhysicsAssetMaxBodies + 1u);
    CHECK(many.sink.Bytes().IsEmpty());
}

// 9.9.3절 PH9e4b: 미적중 → Put → 적중(굽지 않음, 같은 패키지 byte·같은 경고) → verify(다시 굽고
// 일치). 손상 적중(머리만, hull 크기가 머리와 다름)은 Reject하고 다시 굽는다. 내용만 다른 적중은
// 보통 쿠킹이 받고(hull byte를 보지 않는다) verify가 NuggetMismatch로 실패한다.
TEST(PhysicsAssetCook_Nuggets) {
    Vec3d cube[8];
    Corners(CubeHalf, cube);
    PhysicsCookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "physics-asset-cook-nuggets");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(20));
    REQUIRE(FillThreeBodies(scene, cube));
    PhysicsAssetCookProcessor processor;
    NuggetCache* cache = nuggets.cache.Get();
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, cache));
    CHECK(processor.Builds() == 3);
    const ContentHash key = processor.LastNuggetKey();

    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, cache));
    CHECK(processor.Builds() == 3);
    CHECK(Same(first.sink.Bytes(), second.sink.Bytes()));
    CHECK(CountWarnings(second, AssetDiagnosticCode::InvalidSource) == 1);
    CHECK(WarningSetting(second, AssetDiagnosticCode::InvalidSource) ==
          PhysicsAssetCookSetting(2, 1));
    CHECK(scene.Untouched());

    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, cache, true));
    CHECK(processor.Builds() == 6);
    CHECK(Same(first.sink.Bytes(), verify.sink.Bytes()));

    // 저장된 값: 머리와 0이 아닌 hull 둘(거부된 hull은 값이 없다).
    NuggetCacheGetResult stored = cache->GetSccMember(NuggetBucketPhysics, key, scene.asset);
    REQUIRE(stored.status == NuggetStatus::Hit && stored.values.Size() == 3u);
    Array<NuggetValue> original(scene.allocator);
    REQUIRE(
        CopyValues(scene.allocator, stored.values, original, [](usize, Array<uint8>&) noexcept {}));

    // 손상 적중 하나: 머리만.
    Array<NuggetValue> headOnly(scene.allocator);
    REQUIRE(CopyValues(scene.allocator, original, headOnly, [](usize, Array<uint8>&) noexcept {}));
    REQUIRE(headOnly.TryRemoveAt(1, headOnly.Size() - 1));

    REQUIRE(nuggets.Replace(key, scene.asset, headOnly, NuggetBucketPhysics));
    cache = nuggets.cache.Get();
    CookOut rebuilt(scene.allocator);
    REQUIRE(scene.Cook(processor, rebuilt, cache));
    CHECK(processor.Builds() == 9);
    CHECK(Same(first.sink.Bytes(), rebuilt.sink.Bytes()));

    // 손상 적중 둘: 둘째 hull 값이 머리 크기보다 짧다.
    Array<NuggetValue> shortened(scene.allocator);
    REQUIRE(CopyValues(scene.allocator, original, shortened,
                       [](usize index, Array<uint8>& bytes) noexcept {
                           if (index == 2) {
                               // 축소는 실패하지 않는다.
                               (void)bytes.TryResize(bytes.Size() - 1);
                           }
                       }));
    REQUIRE(nuggets.Replace(key, scene.asset, shortened, NuggetBucketPhysics));
    cache = nuggets.cache.Get();
    CookOut resized(scene.allocator);
    REQUIRE(scene.Cook(processor, resized, cache));
    CHECK(processor.Builds() == 12);
    CHECK(Same(first.sink.Bytes(), resized.sink.Bytes()));

    // 내용만 다른 적중: 첫 hull byte 하나를 바꾼다. 보통 쿠킹은 받아 그 byte로 쓰고, verify는
    // NuggetMismatch로 실패한다(에디터 객체는 되돌린 그대로).
    Array<NuggetValue> flipped(scene.allocator);
    REQUIRE(CopyValues(scene.allocator, original, flipped,
                       [](usize index, Array<uint8>& bytes) noexcept {
                           if (index == 1) {
                               const usize last = bytes.Size() - 1;
                               bytes[last] = static_cast<uint8>(bytes[last] ^ 0xFFu);
                           }
                       }));
    REQUIRE(nuggets.Replace(key, scene.asset, flipped, NuggetBucketPhysics));
    cache = nuggets.cache.Get();
    CookOut tampered(scene.allocator);
    REQUIRE(scene.Cook(processor, tampered, cache));
    CHECK(processor.Builds() == 12);
    CHECK(!Same(first.sink.Bytes(), tampered.sink.Bytes()));
    CookOut mismatch(scene.allocator);
    const auto checked = scene.Cook(processor, mismatch, cache, true);
    CHECK(!checked && checked.Error() == ErrorCode::InvalidArgument);
    CHECK(mismatch.failure.code == AssetDiagnosticCode::NuggetMismatch);
    CHECK(processor.Builds() == 15);
    CHECK(mismatch.sink.Bytes().IsEmpty());
    CHECK(scene.Untouched());
}

// 9.9.3절 PH9e4b: 지역 키 입력. 구를 더하거나 convex를 다른 body로 옮기면 적중이다(ref는 새
// body에). margin·convex transform·점 bulk가 바뀌면 미적중이라 다시 굽는다. 무효 transform 경고는
// 적중도 같다.
TEST(PhysicsAssetCook_NuggetKeys) {
    Vec3d cube[8];
    Corners(CubeHalf, cube);
    Vec3d larger[8];
    Corners(CubeHalf * 2.0, larger);
    PhysicsCookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "physics-asset-cook-keys");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(21));
    REQUIRE(scene.AddBody("pelvis") && scene.AddBody("spine"));
    REQUIRE(scene.AddConvex(0, Span<const Vec3d>(cube, 8), Transform::Identity()));
    PhysicsAssetCookProcessor processor;
    NuggetCache* cache = nuggets.cache.Get();
    CookOut base(scene.allocator);
    REQUIRE(scene.Cook(processor, base, cache));
    CHECK(processor.Builds() == 1);
    const ContentHash baseKey = processor.LastNuggetKey();

    REQUIRE(scene.AddSphere(1));
    CookOut sphere(scene.allocator);
    REQUIRE(scene.Cook(processor, sphere, cache));
    CHECK(processor.Builds() == 1 && processor.LastNuggetKey() == baseKey);

    REQUIRE(scene.Edit([](PhysicsAsset& value) noexcept {
        const CollisionConvex moved = value.bodies[0].geometry.convexes[0];
        value.bodies[0].geometry.convexes.Clear();
        return value.bodies[1].geometry.convexes.TryPushBack(moved).IsOk();
    }));
    CookOut moved(scene.allocator);
    REQUIRE(scene.Cook(processor, moved, cache));
    CHECK(processor.Builds() == 1 && processor.LastNuggetKey() == baseKey);
    REQUIRE(scene.Load(moved.sink.Bytes()));
    const PhysicsAsset* asset = scene.Loaded();
    const Package* package = scene.LoadedPackage();
    REQUIRE(asset != nullptr && package != nullptr && asset->bodies.Size() == 2u);
    CHECK(asset->bodies[0].cookedConvexes.IsEmpty());
    REQUIRE(asset->bodies[1].cookedConvexes.Size() == 1u);
    const PhysicsSettings defaults;
    CHECK(MatchesHull(*package, asset->bodies[1].cookedConvexes[0], Span<const Vec3d>(cube, 8),
                      defaults, scene.allocator));

    PhysicsAssetCookProcessor project;
    PhysicsSettings changed;
    changed.collisionMarginFraction = ProjectMarginFraction;
    REQUIRE(project.SetPhysicsSettings(changed));
    CookOut margin(scene.allocator);
    REQUIRE(scene.Cook(project, margin, cache));
    CHECK(project.Builds() == 1 && project.LastNuggetKey() != baseKey);

    REQUIRE(scene.Edit([](PhysicsAsset& value) noexcept {
        value.bodies[1].geometry.convexes[0].transform.translation = Vec3d(1.0, 0.0, 0.0);
        return true;
    }));
    CookOut shifted(scene.allocator);
    REQUIRE(scene.Cook(processor, shifted, cache));
    CHECK(processor.Builds() == 2 && processor.LastNuggetKey() != baseKey);

    REQUIRE(scene.Edit([](PhysicsAsset& value) noexcept {
        value.bodies[1].geometry.convexes[0].transform.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
        return true;
    }));
    // 첫 번은 미적중(굽는다), 둘째는 적중이다 — 경고는 둘 다 같다.
    for (int round = 0; round < 2; ++round) {
        CookOut invalid(scene.allocator);
        REQUIRE(scene.Cook(processor, invalid, cache));
        CHECK(processor.Builds() == 3);
        CHECK(CountWarnings(invalid, AssetDiagnosticCode::InvalidSetting) == 1);
        CHECK(WarningSetting(invalid, AssetDiagnosticCode::InvalidSetting) ==
              PhysicsAssetCookSetting(1, 0));
    }

    // 점 bulk만 다른 convex(단위 transform — 옮긴 base convex와 transform이 같다)는 미적중이다.
    REQUIRE(scene.Edit([](PhysicsAsset& value) noexcept {
        value.bodies[1].geometry.convexes.Clear();
        return true;
    }));
    REQUIRE(scene.AddConvex(1, Span<const Vec3d>(larger, 8), Transform::Identity()));
    CookOut points(scene.allocator);
    REQUIRE(scene.Cook(processor, points, cache));
    CHECK(processor.Builds() == 4 && processor.LastNuggetKey() != baseKey);
}

// 9.9.3절 PH9e4 제품 등록: 설정 문맥이 null이면 InvalidArgument, PhysicsSettings가 없는 문맥이면
// NotFound(기본값으로 굽지 않는다), 호스트 문맥의 Project 층 margin이 처리기에 간다. 등록은
// TypeIdOf<PhysicsAsset>()에 처리기를 건다(null state는 InvalidArgument).
TEST(PhysicsAssetCook_ConfigureAndRegister) {
    SystemAllocator system;
    PhysicsAssetCookProcessor processor;
    const auto nullFailed = ConfigurePhysicsAssetCookPhysics(processor, nullptr);
    CHECK(!nullFailed && nullFailed.Error() == ErrorCode::InvalidArgument);
    {
        TypeRegistry types(system);
        NamePool names(system);
        RegistryOptions options;
        options.names = &names;
        ObjectRegistry objects(system, types, {0x50434650, 1}, options);
        REQUIRE(names.Initialize());
        {
            config::ConfigContext bare(system, objects, config::ConfigContextOptions{});
            REQUIRE(bare.Initialize());
            const auto missing = ConfigurePhysicsAssetCookPhysics(processor, &bare);
            CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    {
        HostSettings settings(system);
        HostSettingsOptions hostOptions;
        hostOptions.modules = &test::ProcessModules();
        REQUIRE(settings.Initialize(hostOptions));
        REQUIRE(settings.CompleteStartup());
        config::ConfigContext& context = settings.Context();
        REQUIRE(context.AddAssignment(config::ConfigLayer::Project, "Test",
                                      "Engine.Physics.collisionMarginFraction", "0.08"));
        REQUIRE(context.Sync());
        REQUIRE(ConfigurePhysicsAssetCookPhysics(processor, &context));
        CHECK(processor.GetPhysicsSettings().collisionMarginFraction == ProjectMarginFraction);
    }

    PhysicsCookScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    CHECK(RegisterPhysicsAssetCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterPhysicsAssetCookProcessor(&processor, table));
    auto found = table.Find(TypeIdOf<PhysicsAsset>());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
}

} // namespace rocks::test::physics_asset_cook_tests_file
