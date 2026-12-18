// 굽기 장면 추출 시험이다(Docs/Design/Ignis 14.8.7절 IG3d): Cornell box 기본 장면의 개수·원점·키·
// 변환·대상 Level 테이블, 결정성(두 번·만드는 순서·seed), 포함 규칙(이동성·ForceSurface·숨김·그림자
// 플래그·광원 조건), 광원 종류별 값 복사, 진단 양성·음성(라이트맵·설정·하늘·볼륨·광원 함수·메시
// 원본), LOD, 부분 굽기, 거울 변환, half UV, 연 패키지 닫기, 텍스처 풀기(하늘 cube 면·회전·상자
// 평균·쿠킹 데이터·IES·IGN030)와 장면 파일 왕복(IG3d3), ISM 가림 인스턴스와 Terrain IGN010(IG3e1).
// Terrain 가림 메시는 IG3e2 시험이다.
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "IgnisTestScenes.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeSceneExtract.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Meta/GeneratedType.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <TargetProfiles/TargetProfile.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureBuildPrepare.h>
#include <World/Actor.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/LocalLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;
namespace bake_scene_extract_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;

namespace {

constexpr uint64 Seed = 0x5eed;
constexpr uint64 OtherSeed = 0x5eee;
constexpr CornellBoxMaterials Materials{AssetId{Guid{0x4d41540000000000ull, 1}},
                                        AssetId{Guid{0x4d41540000000000ull, 2}},
                                        AssetId{Guid{0x4d41540000000000ull, 3}}};
// 집합 색인에 없는 메시 id다.
constexpr AssetId MissingMesh{Guid{0x4d495353494e4700ull, 1}};

// Cornell box 기본 개수다(벽 다섯·블록 둘).
constexpr usize CornellInstances = CornellWallCount + CornellBlockCount;

// 벽 바깥 면까지의 X 가운데(cm)다 — 원점 = floor(center + 이 값).
constexpr double BoundsCenterX = 5.0;

// 라이트맵 해상도 시험 값이다(setter가 거부하는 값 — 저장 데이터처럼 Raw로 쓴다).
constexpr int32 ZeroResolution = 0;
constexpr int32 SmallResolution = 2;
constexpr int32 NegativeResolution = -1;
constexpr int32 HugeResolution = 5000;

// 크기가 2의 거듭제곱이 아닌 packed 텍스처 크기다(IGN026).
constexpr int32 BadTextureSize = 1000;

// 광원 종류 시험 값이다.
constexpr float SpotInner = 20.0f;
constexpr float SpotOuter = 35.0f;
constexpr float PointRadius = 700.0f;

constexpr float Tolerance = 1.0e-3f;
// 텍스처 빌드 프로필 id다(호스트 에디터 — Windows).
constexpr StringView HostProfileId = "Windows";
// 텍스처 scheduler 시험의 worker 수다.
constexpr uint32 TestWorkerCount = 4;

bool Near(float value, float expected, float tolerance = Tolerance) noexcept {
    const bool same = math::Abs(value - expected) <= tolerance;
    if (!same) {
        printf("  value %.9g, expected %.9g\n", static_cast<double>(value),
               static_cast<double>(expected));
    }

    return same;
}

bool NearVector(const Vec3& value, float x, float y, float z) noexcept {
    const bool near = Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
    if (!near) {
        printf("  vector (%g, %g, %g), expected (%g, %g, %g)\n", static_cast<double>(value.x),
               static_cast<double>(value.y), static_cast<double>(value.z), static_cast<double>(x),
               static_cast<double>(y), static_cast<double>(z));
    }

    return near;
}

bool HasFlag(const BakeInstance& instance, BakeInstanceFlags flag) noexcept {
    return (instance.flags & BakeInstanceFlagBit(flag)) != 0;
}

// 편집 World 하나다(끝에 Shutdown).
struct TestWorld {
    TestWorld(AssetEnv& env, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "IgnisExtract";
        desc.kind = WorldKind::Editor;
        desc.context = {0x49474e5857000000ull | context, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("CornellBox");
        if (created) {
            level = created.Value();
        }
    }

    ~TestWorld() noexcept {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown().IsOk());
        }
    }

    bool Ready() const noexcept {
        return world.Get() != nullptr && !level.IsNull() && !world->WorldSettingsActor().IsNull();
    }

    UniquePtr<World> world;
    ObjectHandle level;
};

// 시험 환경이다: 에셋·World 타입, 메모리 프로젝트(disk가 있으면 그 루트 — 저장 시험), 빈 hook
// 테이블로 연 에디터 패키지 집합, 편집 World 하나.
struct Fixture {
    explicit Fixture(const TempProject* disk = nullptr) noexcept
        : registered(RegisterWorldIntegrationTypes(env.modules).IsOk() &&
                     RegisterTerrainTypes(env.modules).IsOk()),
          project(env.allocator, disk != nullptr ? disk->Root() : StringView(MemoryRoot)),
          hooks(env.allocator, env.types), set(env.allocator, SaveConfig(env, project, hooks)),
          scene(env, 1), profile(env.allocator) {
        ready = env.Ready() && registered && project.ready && project.files.Ready() &&
                project.Rebuild() && set.Initialize().IsOk() && scene.Ready() &&
                profile.id.TryAssign(HostProfileId).IsOk();
    }

    World& GetWorld() noexcept {
        return *scene.world;
    }

    // Cornell box 메시를 만들고 장면을 짓는다.
    bool Build(const CornellBoxOptions& options = {}) noexcept {
        auto made = MakeCornellBoxMesh(set, options.guidSeed);
        if (!made) {
            return false;
        }

        mesh = made.Value();
        return BuildIn(scene, options);
    }

    bool BuildIn(TestWorld& target, const CornellBoxOptions& options) noexcept {
        auto built = BuildCornellBox(*target.world, target.level, mesh, Materials, options);
        if (!built) {
            return false;
        }

        box = built.Value();
        return true;
    }

    Result<void> Extract(BakeExtractResult& out, Span<const ObjectHandle> levels = {}) noexcept {
        return ExtractIn(scene, out, levels);
    }

    Result<void> ExtractIn(TestWorld& target, BakeExtractResult& out,
                           Span<const ObjectHandle> levels = {}) noexcept {
        BakeExtractOptions options;
        options.packages = &set;
        options.profile = &profile;
        options.buildLevels = levels;
        return ExtractBakeScene(*target.world, options, out);
    }

    LightBakeKey KeyOf(ObjectHandle object) noexcept {
        auto key = MakeLightBakeKey(GetWorld(), env.allocator, object);
        return key ? key.Value() : LightBakeKey{};
    }

    LightBakeKey PartKey(CornellPart part) noexcept {
        return KeyOf(box.meshes[static_cast<usize>(part)]);
    }

    template <class T, class Fn>
    bool Edit(ObjectHandle object, Fn&& fn) noexcept {
        return static_cast<bool>(GetWorld().With<T>(object, fn));
    }

    template <class Fn>
    bool EditPart(CornellPart part, Fn&& fn) noexcept {
        return Edit<StaticMeshComponent>(box.meshes[static_cast<usize>(part)], fn);
    }

    template <class Fn>
    bool EditSettings(Fn&& fn) noexcept {
        return static_cast<bool>(GetWorld().WithWorldSettings<WorldSettings>(fn));
    }

    // setter를 거치지 않는 int32 필드 쓰기다(저장 데이터처럼 setter 범위 밖 값을 만든다 — Raw
    // 경로는 ReadOnly·setter·통지 없음).
    bool RawWriteInt(CornellPart part, const char* field, int32 value) noexcept {
        return RawWriteIntOn<StaticMeshComponent>(box.meshes[static_cast<usize>(part)], field,
                                                  value);
    }

    // T 객체 하나의 int32 필드를 Raw 경로로 쓴다(RawWriteInt와 같다 — 타입은 객체의 타입).
    template <class T>
    bool RawWriteIntOn(ObjectHandle object, const char* field, int32 value) noexcept {
        auto lease = env.types.Acquire(ObjectTypeIdOf<T>());
        if (!lease) {
            return false;
        }

        PropertyPathBuffer path;
        if (!ParsePropertyPath(lease.Value(), field, path)) {
            return false;
        }

        FieldValue written(env.allocator);
        written.kind = ValueKind::Int32;
        written.signedInteger = value;
        World& world = GetWorld();
        return Edit<T>(object, [&](T& component) noexcept {
            return PathWrite(world.Objects(), world.Access(),
                             PathTarget::Raw(component, lease.Value()), path.View(), written);
        });
    }

    // 하늘을 SpecifiedCubemap으로 cube 에셋에 잇는다(회전 각도·목표 한 변 포함).
    // 하반구 섞기는 lowerBlack일 때만이다(시험 기본은 끔 — 면 색을 그대로 본다).
    bool UseSkyCube(AssetId cube, float angle, int32 resolution, bool lowerBlack = false,
                    const LinearColor& lowerColor = LinearColor::Black()) noexcept {
        SoftObjectRef<Object> reference(env.allocator);
        if (!reference.TryAssign(cube, "").IsOk()) {
            return false;
        }

        return Edit<SkyLightComponent>(box.sky, [&](SkyLightComponent& sky) noexcept {
            if (auto source = sky.SetSourceType(SkyLightSourceType::SpecifiedCubemap); !source) {
                return source;
            }

            if (auto black = sky.SetLowerHemisphereIsBlack(lowerBlack); !black) {
                return black;
            }

            if (auto color = sky.SetLowerHemisphereColor(lowerColor); !color) {
                return color;
            }

            if (auto assigned = sky.SetCubemap(reference); !assigned) {
                return assigned;
            }

            if (auto rotated = sky.SetSourceCubemapAngle(angle); !rotated) {
                return rotated;
            }

            return sky.SetCubemapResolution(resolution);
        });
    }

    // 천장 광원에 IES 텍스처를 잇는다.
    bool UseIes(AssetId texture) noexcept {
        SoftObjectRef<Object> reference(env.allocator);
        if (!reference.TryAssign(texture, "").IsOk()) {
            return false;
        }

        return Edit<LightComponent>(box.light, [&](LightComponent& light) noexcept {
            return light.SetIesTexture(reference);
        });
    }

    // level에 Actor 하나와 그 ISM을 location·scale에 두고 인스턴스(지역 변환)를 넣는다. 메시는
    // useMesh(비면 Cornell 육면체)다. 실패하면 null이다.
    ObjectHandle SpawnIsm(ObjectHandle level, const Vec3d& location,
                          Span<const Transform> instances,
                          ComponentMobility mobility = ComponentMobility::Static,
                          const Vec3d& scale = Vec3d::One(), AssetId useMesh = {}) noexcept {
        World& world = GetWorld();
        SpawnParams params;
        params.level = level;
        auto actor = world.SpawnActor<Actor>(params);
        if (!actor) {
            return {};
        }

        auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!component) {
            return {};
        }

        SoftObjectRef<StaticMesh> meshRef(env.allocator);
        if (!meshRef.TryAssign(useMesh.IsNull() ? mesh : useMesh, "").IsOk()) {
            return {};
        }

        auto edited = world.With<InstancedStaticMeshComponent>(
            component.Value(), [&](InstancedStaticMeshComponent& ism) noexcept -> Result<void> {
                ism.SetMobility(mobility);
                if (auto placed =
                        ism.SetRelativeTransform(Transform(Quatd::Identity(), location, scale));
                    !placed) {
                    return placed;
                }

                if (auto set = ism.SetStaticMesh(meshRef); !set) {
                    return set;
                }

                return ism.AddInstances(instances);
            });
        return edited ? component.Value() : ObjectHandle{};
    }

    // 라이트맵 해상도 override를 setter 범위 밖 값으로 둔다.
    bool OverrideResolution(CornellPart part, int32 resolution) noexcept {
        return EditPart(part,
                        [](StaticMeshComponent& component) noexcept {
                            component.SetOverrideLightMapRes(true);
                        }) &&
               RawWriteInt(part, "overriddenLightMapRes", resolution);
    }

    AssetEnv env;
    bool registered = false;
    Project project;
    AssetTypeHookTable hooks;
    EditorPackageSet set;
    TestWorld scene;
    // 텍스처 빌드 프로필이다(호스트 에디터 — 결정 IGD41).
    TargetProfile profile;
    AssetId mesh;
    CornellBoxScene box;
    bool ready = false;
};

usize CountCode(const BakeExtractResult& result, IgnisDiagnosticCode code) noexcept {
    usize count = 0;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        count += diagnostic.code == code ? 1 : 0;
    }

    return count;
}

const BakeDiagnostic* FindCode(const BakeExtractResult& result, IgnisDiagnosticCode code) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) {
            return &diagnostic;
        }
    }

    return nullptr;
}

void PrintDiagnostics(const BakeExtractResult& result) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        printf("  IGN%03u detail %llu\n", static_cast<unsigned>(diagnostic.code),
               static_cast<unsigned long long>(diagnostic.detail));
    }
}

const BakeInstance* FindInstance(const BakeExtractResult& result, const LightBakeKey& key,
                                 uint32 lod = 0) noexcept {
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == key && instance.lod == lod) {
            return &instance;
        }
    }

    return nullptr;
}

usize InstanceCount(const BakeExtractResult& result, const LightBakeKey& key) noexcept {
    usize count = 0;
    for (const BakeInstance& instance : result.scene.instances) {
        count += instance.key == key ? 1 : 0;
    }

    return count;
}

// 인스턴스의 할당 해상도다(없으면 0).
uint32 ResolutionOf(const BakeExtractResult& result, const BakeInstance& instance) noexcept {
    if (instance.allocation == BakeNoAllocation) {
        return 0;
    }

    return result.scene.allocations[instance.allocation].resolution;
}

// 인스턴스의 첫 머티리얼 조합 에셋이다.
AssetId FirstMaterialOf(const BakeExtractResult& result, const BakeInstance& instance) noexcept {
    const uint32 combo = result.scene.instanceMaterials[instance.firstMaterial];
    return result.scene.materialCombos[combo].material;
}

ContentHash RevisionOf(const BakeExtractResult& result) noexcept {
    auto revision = BakeSceneRevision(result.scene);
    CHECK(static_cast<bool>(revision));
    return revision ? revision.Value() : ContentHash{};
}

} // namespace

// 14.8.7절 IG3d: 기본 장면은 인스턴스 7·할당 7(벽 128·블록 64)·rect 광원 1·메시 1·조합 3·중요도
// 볼륨 1·진단 0이다. 원점 = floor(center + (5, 0, 0)), 키 = MakeLightBakeKey, 변환은 원점 기준이다.
TEST(BakeSceneExtract_CornellBoxDefaultScene) {
    for (const Vec3d center :
         {Vec3d(0.0, 0.0, 0.0), Vec3d(0.5, 0.0, 0.0), Vec3d(100.25, -50.5, 30.0)}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.center = center;
        options.guidSeed = Seed;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(result.diagnostics.IsEmpty());
        const BakeScene& scene = result.scene;
        CHECK(scene.instances.Size() == CornellInstances);
        CHECK(scene.allocations.Size() == CornellInstances);
        CHECK(scene.lights.Size() == 1);
        CHECK(scene.meshes.Size() == 1);
        CHECK(scene.materialCombos.Size() == 3);
        CHECK(scene.importanceVolumes.Size() == 1);
        CHECK(scene.densityVolumes.IsEmpty());
        CHECK(scene.portals.IsEmpty());
        CHECK(!scene.sky);
        const Vec3d origin(math::Floor(center.x + BoundsCenterX), math::Floor(center.y),
                           math::Floor(center.z));
        CHECK(scene.origin == origin);
        REQUIRE(!scene.meshes.IsEmpty());
        CHECK(scene.meshes[0].asset == fixture.mesh);
        CHECK(scene.meshes[0].lod == 0);
        CHECK(!scene.meshes[0].lightmapUvs.IsEmpty());

        // 면마다 키·해상도·머티리얼·변환이다.
        for (usize index = 0; index < CornellInstances; ++index) {
            const CornellPart part = static_cast<CornellPart>(index);
            const BakeInstance* instance = FindInstance(result, fixture.PartKey(part));
            REQUIRE(instance != nullptr);
            CHECK(instance->mesh == 0);
            CHECK(HasFlag(*instance, BakeInstanceFlags::CastShadow));
            CHECK(!HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant));
            const bool block = part == CornellPart::ShortBlock || part == CornellPart::TallBlock;
            CHECK(ResolutionOf(result, *instance) ==
                  static_cast<uint32>(block ? CornellBlockResolution : CornellWallResolution));
            CHECK(result.scene.allocations[instance->allocation].lightmapUvChannel == 1);
            CHECK(FirstMaterialOf(result, *instance) ==
                  ignis_test::detail::CornellPartMaterial(part, Materials));
            const Transform expected = ignis_test::detail::CornellPartTransform(part, center);
            const Vec3d offset = expected.translation - origin;
            CHECK(NearVector(instance->localToWorld.translation, static_cast<float>(offset.x),
                             static_cast<float>(offset.y), static_cast<float>(offset.z)));
        }

        // 바닥은 회전 없이 (565, 575, 10)으로 늘인 단위 정육면체다.
        const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
        REQUIRE(floor != nullptr);
        CHECK(NearVector(floor->localToWorld.axisX, 565.0f, 0.0f, 0.0f));
        CHECK(NearVector(floor->localToWorld.axisY, 0.0f, 575.0f, 0.0f));
        CHECK(NearVector(floor->localToWorld.axisZ, 0.0f, 0.0f, 10.0f));

        // 광원은 천장 바로 아래에서 −Z를 본다.
        REQUIRE(scene.lights.Size() == 1);
        const BakeLight& light = scene.lights[0];
        CHECK(light.key == fixture.KeyOf(fixture.box.light));
        CHECK(light.type == BakeLightType::Rect);
        CHECK(light.mobility == BakeLightMobility::Static);
        CHECK(light.castShadow);
        CHECK(NearVector(light.direction, 0.0f, 0.0f, -1.0f));
        const Vec3d lightAt =
            center + Vec3d(0.0, 0.0, CornellInner * 0.5 - CornellLightDrop) - origin;
        CHECK(NearVector(light.position, static_cast<float>(lightAt.x),
                         static_cast<float>(lightAt.y), static_cast<float>(lightAt.z)));
        CHECK(Near(light.sourceWidth, CornellLightWidth));
        CHECK(Near(light.sourceHeight, CornellLightHeight));
        CHECK(scene.importanceVolumes[0].key == fixture.KeyOf(fixture.box.volume));

        // 대상 Level 테이블은 인스턴스·광원·볼륨과 같은 길이이고 모두 그 Level(패키지 없는
        // Level)이다.
        CHECK(result.instanceLevels.Size() == scene.instances.Size());
        CHECK(result.lightLevels.Size() == scene.lights.Size());
        CHECK(result.volumeLevels.Size() ==
              scene.importanceVolumes.Size() + scene.densityVolumes.Size());
        for (const BakeTargetLevel& level : result.instanceLevels) {
            CHECK(level == BakeTargetLevel{});
        }

        // 쓰기가 추출 결과를 그대로 받는다(정렬·번호 규칙).
        CHECK(static_cast<bool>(BakeSceneRevision(scene)));
    }
}

// 14.8.7절: 같은 World 두 번, 같은 seed로 다른 순서로 만든 장면은 revision이 같고 seed가 다르면
// 다르다.
TEST(BakeSceneExtract_Deterministic) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.guidSeed = Seed;
    REQUIRE(fixture.Build(options));
    BakeExtractResult first;
    BakeExtractResult second;
    REQUIRE(fixture.Extract(first).IsOk());
    REQUIRE(fixture.Extract(second).IsOk());
    const ContentHash revision = RevisionOf(first);
    CHECK(RevisionOf(second) == revision);

    TestWorld reversed(fixture.env, 2);
    REQUIRE(reversed.Ready());
    options.reverseOrder = true;
    REQUIRE(fixture.BuildIn(reversed, options));
    BakeExtractResult other;
    REQUIRE(fixture.ExtractIn(reversed, other).IsOk());
    CHECK(RevisionOf(other) == revision);

    TestWorld reseeded(fixture.env, 3);
    REQUIRE(reseeded.Ready());
    options.reverseOrder = false;
    options.guidSeed = OtherSeed;
    REQUIRE(fixture.BuildIn(reseeded, options));
    BakeExtractResult different;
    REQUIRE(fixture.ExtractIn(reseeded, different).IsOk());
    CHECK(different.status == BakeExtractStatus::Ok);
    CHECK(!(RevisionOf(different) == revision));
}

// 14.8.7절 포함 규칙: 블록 Movable은 빠지고, ForceSurface면 들어가며, 숨긴 벽은 빠진다. 그림자
// 끄기는 CastShadow 플래그를 지운다.
TEST(BakeSceneExtract_MeshInclusionRules) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.blockMobility = ComponentMobility::Movable;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.instances.Size() == CornellWallCount);
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::ShortBlock)) == nullptr);

        for (const CornellPart block : {CornellPart::ShortBlock, CornellPart::TallBlock}) {
            REQUIRE(fixture.EditPart(block, [](StaticMeshComponent& component) noexcept {
                component.SetLightmapType(LightmapType::ForceSurface);
            }));
        }

        BakeExtractResult forced;
        REQUIRE(fixture.Extract(forced).IsOk());
        CHECK(forced.scene.instances.Size() == CornellInstances);
        CHECK(forced.scene.allocations.Size() == CornellInstances);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditPart(CornellPart::Back, [](StaticMeshComponent& component) noexcept {
            component.SetVisibility(false);
        }));
        REQUIRE(fixture.EditPart(CornellPart::Left, [](StaticMeshComponent& component) noexcept {
            component.SetCastStaticShadow(false);
        }));
        REQUIRE(fixture.EditPart(CornellPart::Right, [](StaticMeshComponent& component) noexcept {
            component.SetCastShadow(false);
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.instances.Size() == CornellInstances - 1);
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::Back)) == nullptr);
        const BakeInstance* left = FindInstance(result, fixture.PartKey(CornellPart::Left));
        const BakeInstance* right = FindInstance(result, fixture.PartKey(CornellPart::Right));
        const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
        REQUIRE(left != nullptr);
        REQUIRE(right != nullptr);
        REQUIRE(floor != nullptr);
        CHECK(!HasFlag(*left, BakeInstanceFlags::CastShadow));
        CHECK(!HasFlag(*right, BakeInstanceFlags::CastShadow));
        CHECK(HasFlag(*floor, BakeInstanceFlags::CastShadow));
    }
}

// 14.8.7절 포함 규칙: Movable·세기 0·affectsWorld 거짓 광원은 빠지고(광원·하늘이 없어 IGN001),
// Stationary는 들어가며, castStaticShadows 거짓이면 castShadow가 거짓이다.
TEST(BakeSceneExtract_LightInclusionRules) {
    enum class Change : uint8 {
        Movable,
        ZeroIntensity,
        NotAffectingWorld
    };
    for (const Change change :
         {Change::Movable, Change::ZeroIntensity, Change::NotAffectingWorld}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.lightMobility =
            change == Change::Movable ? ComponentMobility::Movable : ComponentMobility::Static;
        REQUIRE(fixture.Build(options));
        REQUIRE(fixture.Edit<LightComponentBase>(
            fixture.box.light, [&](LightComponentBase& light) noexcept -> Result<void> {
                if (change == Change::ZeroIntensity) {
                    return light.SetIntensity(0.0f);
                }

                if (change == Change::NotAffectingWorld) {
                    return light.SetAffectsWorld(false);
                }

                return Result<void>::Success();
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.lights.IsEmpty());
        CHECK(CountCode(result, IgnisDiagnosticCode::NothingToBake) == 1);
        CHECK(result.status == BakeExtractStatus::Ok);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.lightMobility = ComponentMobility::Stationary;
    REQUIRE(fixture.Build(options));
    REQUIRE(
        fixture.Edit<LightComponentBase>(fixture.box.light, [](LightComponentBase& light) noexcept {
            return light.SetCastStaticShadows(false);
        }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.scene.lights.Size() == 1);
    CHECK(result.scene.lights[0].mobility == BakeLightMobility::Stationary);
    CHECK(!result.scene.lights[0].castShadow);
    CHECK(result.diagnostics.IsEmpty());
}

// 14.8.7절: point·spot·directional·rect마다 위치·방향(원점 기준)·각·크기·감쇠 칸이 컴포넌트 값과
// 같다. spot이 point로 잘못 갈리지 않는다.
TEST(BakeSceneExtract_LightKindValues) {
    for (const BakeLightType type : {BakeLightType::Point, BakeLightType::Spot,
                                     BakeLightType::Directional, BakeLightType::Rect}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.light = type;
        REQUIRE(fixture.Build(options));
        if (type == BakeLightType::Point || type == BakeLightType::Spot) {
            REQUIRE(fixture.Edit<LocalLightComponent>(
                fixture.box.light, [](LocalLightComponent& light) noexcept {
                    return light.SetAttenuationRadius(PointRadius);
                }));
        }

        if (type == BakeLightType::Spot) {
            REQUIRE(fixture.Edit<SpotLightComponent>(
                fixture.box.light, [](SpotLightComponent& light) noexcept -> Result<void> {
                    if (auto outer = light.SetOuterConeAngle(SpotOuter); !outer) {
                        return outer;
                    }

                    return light.SetInnerConeAngle(SpotInner);
                }));
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.scene.lights.Size() == 1);
        const BakeLight& light = result.scene.lights[0];
        CHECK(light.type == type);
        const Vec3d origin = result.scene.origin;
        switch (type) {
        case BakeLightType::Point:
        case BakeLightType::Spot:
        case BakeLightType::Rect: {
            const Vec3d at = Vec3d(0.0, 0.0, CornellInner * 0.5 - CornellLightDrop) - origin;
            CHECK(NearVector(light.position, static_cast<float>(at.x), static_cast<float>(at.y),
                             static_cast<float>(at.z)));
            CHECK(NearVector(light.direction, 0.0f, 0.0f, -1.0f));
            break;
        }
        case BakeLightType::Directional: {
            const double pitch = CornellSunPitch * math::Pi<double> / 180.0;
            CHECK(NearVector(light.direction, static_cast<float>(math::Cos(pitch)), 0.0f,
                             static_cast<float>(math::Sin(pitch))));
            break;
        }
        }

        if (type == BakeLightType::Point || type == BakeLightType::Spot) {
            CHECK(Near(light.attenuationRadius, PointRadius));
        }

        if (type == BakeLightType::Spot) {
            CHECK(Near(light.innerConeAngle, SpotInner));
            CHECK(Near(light.outerConeAngle, SpotOuter));
        }

        if (type == BakeLightType::Rect) {
            CHECK(Near(light.sourceWidth, CornellLightWidth));
            CHECK(Near(light.sourceHeight, CornellLightHeight));
        }
    }
}

// 14.8.7절 라이트맵 진단: UV 채널 없음 IGN002 detail 2, override 0 IGN002 detail 1(할당 없음),
// override 2 IGN015, override −1·5000 IGN004(Blocked), ForceVolumetric + 5000은 진단 없음.
TEST(BakeSceneExtract_LightmapResolutionDiagnostics) {
    struct Case {
        int32 resolution;
        IgnisDiagnosticCode code;
        uint64 detail;
        bool allocated;
        BakeExtractStatus status;
    };

    const Case cases[] = {
        {ZeroResolution, IgnisDiagnosticCode::LightmapUvMissing, 1, false, BakeExtractStatus::Ok},
        {SmallResolution, IgnisDiagnosticCode::LightmapResolutionTooSmall,
         static_cast<uint64>(SmallResolution), true, BakeExtractStatus::Ok},
        {NegativeResolution, IgnisDiagnosticCode::LightmapResolutionOutOfRange,
         static_cast<uint64>(static_cast<int64>(NegativeResolution)), false,
         BakeExtractStatus::Blocked},
        {HugeResolution, IgnisDiagnosticCode::LightmapResolutionOutOfRange,
         static_cast<uint64>(HugeResolution), false, BakeExtractStatus::Blocked},
    };

    for (const Case& item : cases) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.OverrideResolution(CornellPart::Floor, item.resolution));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == item.status);
        REQUIRE(result.diagnostics.Size() == 1);
        const BakeDiagnostic& diagnostic = result.diagnostics[0];
        CHECK(diagnostic.code == item.code);
        CHECK(diagnostic.detail == item.detail);
        CHECK(diagnostic.objectKey == fixture.PartKey(CornellPart::Floor));
        if (item.status == BakeExtractStatus::Ok) {
            const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
            REQUIRE(floor != nullptr);
            CHECK((floor->allocation != BakeNoAllocation) == item.allocated);
            CHECK(result.scene.allocations.Size() ==
                  (item.allocated ? CornellInstances : CornellInstances - 1));
        }
    }

    // 볼륨 라이트맵 강제면 해상도를 보지 않는다.
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.OverrideResolution(CornellPart::Floor, HugeResolution));
    REQUIRE(fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& component) noexcept {
        component.SetLightmapType(LightmapType::ForceVolumetric);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.scene.allocations.Size() == CornellInstances - 1);
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    CHECK(floor->allocation == BakeNoAllocation);
    CHECK(HasFlag(*floor, BakeInstanceFlags::ForceVolumetric));
}

// 14.8.7절 라이트맵 UV 진단: UV 채널이 없는 메시는 컴포넌트마다 IGN002 detail 2(할당 없음), 겹친
// 라이트맵 UV는 (메시, LOD)마다 IGN003 하나, 좌표 번호 3인 UV 1채널 메시는 IGN031 detail 1과 채널
// 0 굽기다.
TEST(BakeSceneExtract_LightmapUvDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.uvs = BakeTestUvs::None;
        spec.generateLightmapUvs = false;
        spec.lightMapCoordinateIndex = 0;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvMissing) == CornellInstances);
        const BakeDiagnostic* missing = FindCode(result, IgnisDiagnosticCode::LightmapUvMissing);
        REQUIRE(missing != nullptr);
        CHECK(missing->detail == 2);
        CHECK(result.scene.instances.Size() == CornellInstances);
        CHECK(result.scene.allocations.IsEmpty());
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.generateLightmapUvs = false;
        spec.lightMapCoordinateIndex = 0;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) == 1);
        CHECK(result.scene.allocations.Size() == CornellInstances);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.generateLightmapUvs = false;
    spec.lightMapCoordinateIndex = 3;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    const BakeDiagnostic* adjusted = FindCode(result, IgnisDiagnosticCode::LightmapSettingAdjusted);
    REQUIRE(adjusted != nullptr);
    CHECK(adjusted->detail == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapSettingAdjusted) == 1);
    REQUIRE(result.scene.allocations.Size() == CornellInstances);
    for (const BakeAllocation& allocation : result.scene.allocations) {
        CHECK(allocation.lightmapUvChannel == 0);
    }
}

// 14.8.7절 설정·장면 진단: 중요도 볼륨 없음 IGN006, 설정 범위 밖 IGN026(Blocked),
// forceNoPrecomputedLighting은 Disabled·IGN027, forceVolumeLightmapsOnly는 할당 0·ForceVolumetric.
TEST(BakeSceneExtract_SettingDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.importanceVolume = false;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Ok);
        REQUIRE(result.diagnostics.Size() == 1);
        CHECK(result.diagnostics[0].code == IgnisDiagnosticCode::ImportanceVolumeMissing);
        CHECK(result.scene.importanceVolumes.IsEmpty());
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        REQUIRE(result.diagnostics.Size() == 1);
        const BakeDiagnostic& diagnostic = result.diagnostics[0];
        CHECK(diagnostic.code == IgnisDiagnosticCode::SettingOutOfRange);
        CHECK(diagnostic.severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostic.detail ==
              static_cast<uint64>(LightBakeWorldSettingsField::PackedLightAndShadowMapTextureSize));
        CHECK(diagnostic.objectKey == fixture.KeyOf(fixture.GetWorld().WorldSettingsActor()));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditSettings(
            [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Disabled);
        REQUIRE(result.diagnostics.Size() == 1);
        CHECK(result.diagnostics[0].code == IgnisDiagnosticCode::PrecomputedLightingDisabled);
        CHECK(result.diagnostics[0].severity == IgnisDiagnosticSeverity::Info);
        CHECK(result.scene.instances.IsEmpty());
        CHECK(result.scene.lights.IsEmpty());
        // 메시를 열지 않았다(집합의 패키지 수가 그대로).
        CHECK(fixture.set.Count() == 1);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.settings.forceVolumeLightmapsOnly);
    CHECK(result.scene.allocations.IsEmpty());
    REQUIRE(result.scene.instances.Size() == CornellInstances);
    for (const BakeInstance& instance : result.scene.instances) {
        CHECK(HasFlag(instance, BakeInstanceFlags::ForceVolumetric));
    }
}

// 14.8.7절 하늘 진단: CapturedScene 하늘 IGN008 detail 1(Blocked), cubemap 없는 SpecifiedCubemap
// IGN030 detail 1(Blocked), 하늘 둘은 키가 큰 쪽에 IGN029.
TEST(BakeSceneExtract_SkyDiagnostics) {
    for (const SkyLightSourceType source :
         {SkyLightSourceType::CapturedScene, SkyLightSourceType::SpecifiedCubemap}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        REQUIRE(
            fixture.Edit<SkyLightComponent>(fixture.box.sky, [&](SkyLightComponent& sky) noexcept {
                return sky.SetSourceType(source);
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        const IgnisDiagnosticCode code = source == SkyLightSourceType::CapturedScene
                                             ? IgnisDiagnosticCode::SkyCaptureSourceMissing
                                             : IgnisDiagnosticCode::ReferencedTextureMissing;
        const BakeDiagnostic* diagnostic = FindCode(result, code);
        REQUIRE(diagnostic != nullptr);
        CHECK(diagnostic->detail == 1);
        CHECK(diagnostic->severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostic->objectKey == fixture.KeyOf(fixture.box.sky));
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const ObjectHandle first = fixture.box.sky;
    CornellBoxScene secondScene;
    options.guidSeed = OtherSeed;
    REQUIRE(
        ignis_test::detail::SpawnSky(fixture.GetWorld(), fixture.scene.level, options, secondScene)
            .IsOk());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeDiagnostic* multiple = FindCode(result, IgnisDiagnosticCode::MultipleSkyLights);
    REQUIRE(multiple != nullptr);
    CHECK(CountCode(result, IgnisDiagnosticCode::MultipleSkyLights) == 1);
    const LightBakeKey firstKey = fixture.KeyOf(first);
    const LightBakeKey secondKey = fixture.KeyOf(secondScene.sky);
    const LightBakeKey larger = LightBakeKeyLess(firstKey, secondKey) ? secondKey : firstKey;
    CHECK(multiple->objectKey == larger);
}

// 14.8.7절 볼륨·광원 진단: 부모가 형상이 아닌 볼륨 역할은 IGN028 detail 1, 광원 함수는 IGN011.
TEST(BakeSceneExtract_VolumeAndLightFunctionDiagnostics) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params;
    params.level = fixture.scene.level;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto role = world.AddComponent<LightBakeImportanceVolumeComponent>(actor.Value());
    REQUIRE(static_cast<bool>(role));

    SoftObjectRef<Object> function(fixture.env.allocator);
    REQUIRE(function.TryAssign(Materials.white, "").IsOk());
    REQUIRE(fixture.Edit<LightComponent>(fixture.box.light, [&](LightComponent& light) noexcept {
        return light.SetLightFunctionMaterial(function);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    const BakeDiagnostic* shape = FindCode(result, IgnisDiagnosticCode::VolumeShapeMissing);
    REQUIRE(shape != nullptr);
    CHECK(shape->detail == 1);
    CHECK(shape->objectKey == fixture.KeyOf(role.Value()));
    const BakeDiagnostic* ignored = FindCode(result, IgnisDiagnosticCode::LightFunctionIgnored);
    REQUIRE(ignored != nullptr);
    CHECK(ignored->objectKey == fixture.KeyOf(fixture.box.light));
    // 광원은 함수 없이 굽는다.
    CHECK(result.scene.lights.Size() == 1);
    CHECK(result.scene.importanceVolumes.Size() == 1);
}

// 14.8.7절 메시 원본: 색인에 없는 메시 id는 IGN032 detail 1(Blocked, 그 인스턴스 없음), 원본 LOD가
// 모두 빈 메시는 IGN032 detail 2다. packages null은 InvalidArgument다.
TEST(BakeSceneExtract_MeshSourceDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        SoftObjectRef<StaticMesh> missing(fixture.env.allocator);
        REQUIRE(missing.TryAssign(MissingMesh, "").IsOk());
        REQUIRE(fixture.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
            return component.SetStaticMesh(missing);
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        const BakeDiagnostic* unavailable =
            FindCode(result, IgnisDiagnosticCode::MeshSourceUnavailable);
        REQUIRE(unavailable != nullptr);
        CHECK(unavailable->detail == 1);
        CHECK(unavailable->objectKey == fixture.PartKey(CornellPart::Floor));
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::Floor)) == nullptr);
        CHECK(result.scene.instances.Size() == CornellInstances - 1);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.emptySources = true;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(CountCode(result, IgnisDiagnosticCode::MeshSourceUnavailable) == 1);
        const BakeDiagnostic* unavailable =
            FindCode(result, IgnisDiagnosticCode::MeshSourceUnavailable);
        REQUIRE(unavailable != nullptr);
        CHECK(unavailable->detail == 2);
        CHECK(result.scene.instances.IsEmpty());
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractOptions options;
    BakeExtractResult result;
    auto extracted = ExtractBakeScene(fixture.GetWorld(), options, result);
    REQUIRE(!extracted);
    CHECK(extracted.Error() == ErrorCode::InvalidArgument);
    CHECK(result.scene.instances.IsEmpty());
}

// 14.8.7절: Blocked일 때 진단이 여럿(IGN004·IGN026·IGN008)이면 모두 나온다.
TEST(BakeSceneExtract_BlockedKeepsAllErrors) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    REQUIRE(fixture.OverrideResolution(CornellPart::Floor, HugeResolution));
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
    }));
    REQUIRE(fixture.Edit<SkyLightComponent>(fixture.box.sky, [](SkyLightComponent& sky) noexcept {
        return sky.SetSourceType(SkyLightSourceType::CapturedScene);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapResolutionOutOfRange) == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::SettingOutOfRange) == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::SkyCaptureSourceMissing) == 1);

    // 진단은 (code, object 유무, 키, detail) 순이다.
    for (usize index = 1; index < result.diagnostics.Size(); ++index) {
        CHECK(static_cast<uint16>(result.diagnostics[index - 1].code) <=
              static_cast<uint16>(result.diagnostics[index].code));
    }
}

// 14.8.7절 LOD: 원본 LOD 둘인 메시는 LOD마다 인스턴스·할당(64 → 32)이고, 축소 LOD만 둔 메시는
// LOD 0 인스턴스만이다.
TEST(BakeSceneExtract_LodInstances) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.sourceLods = 2;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.scene.meshes.Size() == 2);
        CHECK(result.scene.instances.Size() == CornellInstances * 2);
        CHECK(result.scene.allocations.Size() == CornellInstances * 2);
        const LightBakeKey key = fixture.PartKey(CornellPart::ShortBlock);
        const BakeInstance* lod0 = FindInstance(result, key, 0);
        const BakeInstance* lod1 = FindInstance(result, key, 1);
        REQUIRE(lod0 != nullptr);
        REQUIRE(lod1 != nullptr);
        CHECK(ResolutionOf(result, *lod0) == static_cast<uint32>(CornellBlockResolution));
        CHECK(ResolutionOf(result, *lod1) == static_cast<uint32>(CornellBlockResolution / 2));
        CHECK(lod0->mesh != lod1->mesh);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.reducedLods = 1;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.scene.meshes.Size() == 1);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(InstanceCount(result, fixture.PartKey(CornellPart::Floor)) == 1);
}

// 14.8.7절 부분 굽기: buildLevels = 주 Level이면 다른 Level 메시는 OccluderOnly·할당 없음이고 그
// Level 광원은 들어간다.
TEST(BakeSceneExtract_PartialBuild) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    auto other = world.CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    CornellBoxOptions options;
    options.light = BakeLightType::Point;
    options.guidSeed = OtherSeed;
    CornellBoxScene extra;
    REQUIRE(ignis_test::detail::SpawnPart(world, other.Value(), fixture.mesh, Materials, options,
                                          CornellPart::Divider, extra)
                .IsOk());
    REQUIRE(ignis_test::detail::SpawnLight(world, other.Value(), options, extra).IsOk());

    const ObjectHandle levels[] = {fixture.scene.level};
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result, levels).IsOk());
    PrintDiagnostics(result);
    CHECK(result.scene.instances.Size() == CornellInstances + 1);
    CHECK(result.scene.allocations.Size() == CornellInstances);
    const BakeInstance* occluder =
        FindInstance(result, fixture.KeyOf(extra.meshes[static_cast<usize>(CornellPart::Divider)]));
    REQUIRE(occluder != nullptr);
    CHECK(HasFlag(*occluder, BakeInstanceFlags::OccluderOnly));
    CHECK(occluder->allocation == BakeNoAllocation);
    CHECK(result.scene.lights.Size() == 2);
    CHECK(result.lightLevels.Size() == 2);
}

// 14.8.7절 변환·UV: 거울 변환(축척 −1) 인스턴스는 NegativeDeterminant이고, useFullPrecisionUVs가
// 거짓(기본)이면 담긴 라이트맵 UV가 half로 나타낼 수 있는 값이다.
TEST(BakeSceneExtract_MirroredAndHalfUvs) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params = SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), Vec3d(-50.0, 50.0, 50.0)),
        fixture.scene.level);
    params.entityGuid = Guid{0x4d4952524f520000ull, Seed};
    auto actor = world.SpawnActor<StaticMeshActor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto component =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    REQUIRE(static_cast<bool>(component));
    SoftObjectRef<StaticMesh> meshRef(fixture.env.allocator);
    REQUIRE(meshRef.TryAssign(fixture.mesh, "").IsOk());
    REQUIRE(fixture.Edit<StaticMeshComponent>(component.Value(),
                                              [&](StaticMeshComponent& value) noexcept {
                                                  value.SetMobility(ComponentMobility::Static);
                                                  return value.SetStaticMesh(meshRef);
                                              }));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeInstance* mirrored = FindInstance(result, fixture.KeyOf(component.Value()));
    REQUIRE(mirrored != nullptr);
    CHECK(HasFlag(*mirrored, BakeInstanceFlags::NegativeDeterminant));
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    CHECK(!HasFlag(*floor, BakeInstanceFlags::NegativeDeterminant));

    REQUIRE(result.scene.meshes.Size() == 1);
    const Array<Vec2>& uvs = result.scene.meshes[0].lightmapUvs;
    REQUIRE(!uvs.IsEmpty());
    for (const Vec2& uv : uvs) {
        CHECK(Float16::FromFloat(uv.x).ToFloat() == uv.x);
        CHECK(Float16::FromFloat(uv.y).ToFloat() == uv.y);
    }
}

// 14.8.7절: 추출이 연 패키지는 끝나면 닫혀 있고, 미리 열어 둔 패키지는 열린 채다.
TEST(BakeSceneExtract_ClosesPackagesItOpened) {
    TempProject root("ignis-extract");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    REQUIRE(fixture.Build());
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    REQUIRE(fixture.set.Find(fixture.mesh) == nullptr);

    // 다른 메시는 열어 둔다(저장하지 않은 새 패키지).
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/OpenCube";
    spec.variant = 1;
    auto open = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(open));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(fixture.set.Find(fixture.mesh) == nullptr);
    CHECK(fixture.set.Find(open.Value()) != nullptr);
}

namespace {

// 하늘 cube 시험 면 색이다(+X·−X·+Y·−Y·+Z·−Z 순서 — half로 정확히 나타나는 값).
constexpr usize CubeFaces = 6;
constexpr LinearColor FaceColors[CubeFaces] = {
    LinearColor(1.0f, 0.0f, 0.0f, 1.0f),   LinearColor(0.0f, 1.0f, 0.0f, 1.0f),
    LinearColor(0.0f, 0.0f, 1.0f, 1.0f),   LinearColor(0.5f, 0.5f, 0.0f, 1.0f),
    LinearColor(0.0f, 0.25f, 0.75f, 1.0f), LinearColor(2.0f, 4.0f, 0.125f, 1.0f)};

// Z축 90° 회전에서 목표 면마다 보이는 원본 면이다((x, y) → (−y, x) — +X는 +Y를 본다).
constexpr usize RotatedSource[CubeFaces] = {2, 3, 1, 0, 4, 5};
constexpr float QuarterTurn = 90.0f;

// 하늘 cube 한 변(원본 = 목표)과 첫 mip bilinear 시험의 원본·목표 한 변이다.
constexpr uint32 SkySize = 8;
constexpr uint32 LargeSkySize = 64;
constexpr uint32 SmallSkyTarget = 16;
// 목표 texel 하나가 덮는 원본 texel 수(한 축)다.
constexpr uint32 BoxSpan = LargeSkySize / SmallSkyTarget;
// half 반올림 허용 오차다(상대 2^-11 — 값 4 이하).
constexpr float HalfTolerance = 4.0f / 2048.0f;

// IES 텍스처 한 변이다.
constexpr uint32 IesSize = 4;

constexpr StringView SkyPath = "/Game/Ignis/SkyCube";
constexpr StringView IesPath = "/Game/Ignis/IesProfile";
constexpr uint64 IesVariant = 1;

// 면마다 단색인 cube texel이다.
Array<LinearColor> SolidCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 index = 0; index < size * size; ++index) {
            CHECK(texels.TryPushBack(FaceColors[face]).IsOk());
        }
    }

    return texels;
}

// 값이 texel 자리인 cube다(r = x, g = y, b = 면 번호).
Array<LinearColor> PositionCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                CHECK(texels
                          .TryPushBack(LinearColor(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(face), 1.0f))
                          .IsOk());
            }
        }
    }

    return texels;
}

// 면마다 바둑판인 cube다((x + y)가 짝수면 0, 홀수면 1). 상자 축소 한 번이면 모두 0.5다.
Array<LinearColor> CheckerCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const float value = static_cast<float>((x + y) % 2);
                CHECK(texels.TryPushBack(LinearColor(value, value, value, 1.0f)).IsOk());
            }
        }
    }

    return texels;
}

// IES 값이다(첫 채널 = 번호 / 16, 나머지 채널은 다르게 — 첫 채널만 쓰는지 본다).
Array<LinearColor> IesTexels(Allocator& allocator) noexcept {
    Array<LinearColor> texels(allocator);
    for (uint32 index = 0; index < IesSize * IesSize; ++index) {
        const float value = static_cast<float>(index) / static_cast<float>(IesSize * IesSize);
        CHECK(texels.TryPushBack(LinearColor(value, 1.0f - value, 0.5f, 1.0f)).IsOk());
    }

    return texels;
}

BakeTestTextureSpec CubeSpec(const Array<LinearColor>& texels, uint32 size) noexcept {
    BakeTestTextureSpec spec;
    spec.path = SkyPath;
    spec.size = size;
    spec.slices = static_cast<uint32>(CubeFaces);
    spec.texels = texels.View();
    return spec;
}

BakeTestTextureSpec IesSpec(const Array<LinearColor>& texels) noexcept {
    BakeTestTextureSpec spec;
    spec.path = IesPath;
    spec.variant = IesVariant;
    spec.cube = false;
    spec.size = IesSize;
    spec.slices = 1;
    spec.texels = texels.View();
    return spec;
}

bool NearColor(const LinearColor& value, const LinearColor& expected) noexcept {
    return Near(value.r, expected.r) && Near(value.g, expected.g) && Near(value.b, expected.b) &&
           Near(value.a, expected.a);
}

// 하늘 면 하나가 모두 color인지다.
bool FaceIs(const BakeSky& sky, usize face, const LinearColor& color) noexcept {
    const usize texels = static_cast<usize>(sky.resolution) * sky.resolution;
    for (usize index = 0; index < texels; ++index) {
        if (!NearColor(sky.faces[face * texels + index], color)) {
            printf("  face %zu texel %zu\n", face, index);
            return false;
        }
    }

    return true;
}

// 진단 하나가 code·detail·수준·object로 있는지다.
bool HasDiagnostic(const BakeExtractResult& result, IgnisDiagnosticCode code, uint64 detail,
                   IgnisDiagnosticSeverity severity, const LightBakeKey& object) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && diagnostic.detail == detail &&
            diagnostic.severity == severity && diagnostic.objectKey == object) {
            return true;
        }
    }

    return false;
}

// IGN030처럼 detail 위 32bit에 원인을 두는 진단이 아래 32bit(종류)로 있는지다.
bool HasDiagnosticKind(const BakeExtractResult& result, IgnisDiagnosticCode code, uint64 kind,
                       IgnisDiagnosticSeverity severity, const LightBakeKey& object) noexcept {
    constexpr uint64 KindMask = 0xffffffffull;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && (diagnostic.detail & KindMask) == kind &&
            diagnostic.severity == severity && diagnostic.objectKey == object) {
            return true;
        }
    }

    return false;
}

// code 진단 첫째의 원인(detail 위 32bit — AssetDiagnosticCode 값)이다. 없으면 UINT64_MAX다.
uint64 DiagnosticCause(const BakeExtractResult& result, IgnisDiagnosticCode code) noexcept {
    constexpr uint32 CauseShift = 32;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) {
            return diagnostic.detail >> CauseShift;
        }
    }

    return ~uint64{0};
}

} // namespace

// 14.8.7절: 위도·경도 원본 cube(slice 1 — HDRI 하늘)도 IGN030 없이 읽는다(빌드 첫 단계가 6면으로
// 바꾼다). 한 색 원본이면 모든 면이 그 색이다.
TEST(BakeSceneExtract_SkyLongLat) {
    const LinearColor color(0.5f, 0.25f, 2.0f, 1.0f);
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    Array<LinearColor> texels(fixture.env.allocator);
    for (uint32 index = 0; index < SkySize * SkySize; ++index) {
        REQUIRE(texels.TryPushBack(color).IsOk());
    }

    BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
    spec.slices = 1;
    auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 0);
    REQUIRE(result.scene.sky.HasValue());
    for (usize face = 0; face < CubeFaces; ++face) {
        CHECK(FaceIs(result.scene.sky.Value(), face, color));
    }
}

// 14.8.7절 텍스처 풀기: 면마다 단색인 cube 원본이면 faces가 그 색이다. sourceCubemapAngle 90°면
// 옆면 색이 돈다(+X에 +Y — UE CopyCubemapToCubeFaceColorPS). IES가 없으면 iesProfile도 없다.
TEST(BakeSceneExtract_SkyCubeFaces) {
    for (const float angle : {0.0f, QuarterTurn}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        REQUIRE(fixture.UseSkyCube(cube.Value(), angle, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        CHECK(sky.resolution == SkySize);
        REQUIRE(sky.faces.Size() == CubeFaces * SkySize * SkySize);
        for (usize face = 0; face < CubeFaces; ++face) {
            const usize source = angle == 0.0f ? face : RotatedSource[face];
            CHECK(FaceIs(sky, face, FaceColors[source]));
        }

        REQUIRE(result.scene.lights.Size() == 1);
        CHECK(!result.scene.lights[0].iesProfile);
    }
}

// 14.8.7절: 원본 한 변 64·목표 16이면 첫 mip을 bilinear로 읽은 값이다(상자 축소 없음 — 목표
// texel 중심은 원본 4x + 1.5 자리라 r·g는 두 texel의 가운데, b는 면 번호. UE
// CopyCubemapToCubeFaceColorPS는 TextureCubeSampleLevel(…, 0)이다).
TEST(BakeSceneExtract_SkyFirstMipBilinear) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> texels = PositionCube(fixture.env.allocator, LargeSkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, LargeSkySize));
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SmallSkyTarget)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.scene.sky.HasValue());
    const BakeSky& sky = result.scene.sky.Value();
    REQUIRE(sky.resolution == SmallSkyTarget);
    REQUIRE(sky.faces.Size() == CubeFaces * SmallSkyTarget * SmallSkyTarget);
    const float blockCenter = static_cast<float>(BoxSpan - 1) * 0.5f;
    bool same = true;
    for (usize face = 0; face < CubeFaces && same; ++face) {
        for (uint32 y = 0; y < SmallSkyTarget && same; ++y) {
            for (uint32 x = 0; x < SmallSkyTarget && same; ++x) {
                const LinearColor expected(static_cast<float>(x * BoxSpan) + blockCenter,
                                           static_cast<float>(y * BoxSpan) + blockCenter,
                                           static_cast<float>(face), 1.0f);
                same = NearColor(sky.faces[(face * SmallSkyTarget + y) * SmallSkyTarget + x],
                                 expected);
            }
        }
    }

    CHECK(same);
}

// 14.8.7절: 원본 없는 cube·IES는 IGN023(detail 1 하늘·2 IES)이고 쿠킹 데이터에서 같은 값을
// 푼다(비압축 RGBA32F·RGBA16F — 값은 half로 정확히 나타난다).
TEST(BakeSceneExtract_CookedTextures) {
    for (const graphics::PixelFormat format :
         {graphics::PixelFormat::RGBA32Float, graphics::PixelFormat::RGBA16Float}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> cubeTexels = SolidCube(fixture.env.allocator, SkySize);
        BakeTestTextureSpec cubeSpec = CubeSpec(cubeTexels, SkySize);
        cubeSpec.cooked = true;
        cubeSpec.cookedFormat = format;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, cubeSpec);
        REQUIRE(static_cast<bool>(cube));
        const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec iesSpec = IesSpec(iesTexels);
        iesSpec.cooked = true;
        iesSpec.cookedFormat = format;
        auto ies = MakeBakeTestTexture(fixture.set, Seed, iesSpec);
        REQUIRE(static_cast<bool>(ies));
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        REQUIRE(fixture.UseIes(ies.Value()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 2);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TextureSourceMissing, 1,
                            IgnisDiagnosticSeverity::Warning, fixture.KeyOf(fixture.box.sky)));
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TextureSourceMissing, 2,
                            IgnisDiagnosticSeverity::Warning, fixture.KeyOf(fixture.box.light)));
        REQUIRE(result.scene.sky.HasValue());
        for (usize face = 0; face < CubeFaces; ++face) {
            CHECK(FaceIs(result.scene.sky.Value(), face, FaceColors[face]));
        }

        REQUIRE(result.scene.lights.Size() == 1);
        REQUIRE(result.scene.lights[0].iesProfile.HasValue());
        const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();
        REQUIRE(profile.values.Size() == iesTexels.Size());
        for (usize index = 0; index < iesTexels.Size(); ++index) {
            CHECK(Near(profile.values[index], iesTexels[index].r));
        }
    }
}

// 14.8.7절: IES 텍스처 원본이면 iesProfile이 width × height 첫 채널 테이블이다(IGN023 없음).
TEST(BakeSceneExtract_IesProfile) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(texels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
    REQUIRE(result.scene.lights.Size() == 1);
    REQUIRE(result.scene.lights[0].iesProfile.HasValue());
    const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();
    CHECK(profile.width == IesSize);
    CHECK(profile.height == IesSize);
    REQUIRE(profile.values.Size() == texels.Size());
    for (usize index = 0; index < texels.Size(); ++index) {
        CHECK(Near(profile.values[index], texels[index].r));
    }
}

// 14.8.7절: 타입이 다른 참조(하늘에 Texture2D, IES에 TextureCube)·slice 수 불일치·지원하지 않는
// 쿠킹 형식·없는 에셋은 Error IGN030(detail 1 하늘·2 IES)이고 굽기가 막힌다(IGN023은 없다).
TEST(BakeSceneExtract_TextureDiagnostics) {
    enum class Case : uint8 {
        SkyIsTexture2D,
        IesIsCube,
        SkySlices,
        SkyFormat,
        SkyMissing
    };

    for (const Case which : {Case::SkyIsTexture2D, Case::IesIsCube, Case::SkySlices,
                             Case::SkyFormat, Case::SkyMissing}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = which != Case::IesIsCube;
        REQUIRE(fixture.Build(options));
        Array<LinearColor> texels(fixture.env.allocator);
        BakeTestTextureSpec spec;
        spec.path = SkyPath;
        spec.size = SkySize;
        switch (which) {
        case Case::SkyIsTexture2D:
            spec.cube = false;
            spec.slices = 1;
            break;
        case Case::IesIsCube:
        case Case::SkyMissing:
            spec.slices = static_cast<uint32>(CubeFaces);
            break;
        case Case::SkySlices:
            // slice 1은 위도·경도 원본이라 받는다 — 2는 cube 규칙 위반이다.
            spec.slices = 2;
            break;
        case Case::SkyFormat:
            spec.slices = static_cast<uint32>(CubeFaces);
            spec.cooked = true;
            spec.cookedFormat = graphics::PixelFormat::R8Sint;
            break;
        }

        for (uint32 index = 0; index < spec.size * spec.size * spec.slices; ++index) {
            REQUIRE(texels.TryPushBack(FaceColors[0]).IsOk());
        }

        spec.texels = texels.View();
        auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(texture));
        const AssetId used = which == Case::SkyMissing ? MissingMesh : texture.Value();
        if (which == Case::IesIsCube) {
            REQUIRE(fixture.UseIes(used));
        } else {
            REQUIRE(fixture.UseSkyCube(used, 0.0f, static_cast<int32>(SkySize)));
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 1);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
        const bool ies = which == Case::IesIsCube;
        CHECK(HasDiagnosticKind(result, IgnisDiagnosticCode::ReferencedTextureMissing, ies ? 2 : 1,
                                IgnisDiagnosticSeverity::Error,
                                fixture.KeyOf(ies ? fixture.box.light : fixture.box.sky)));
        // 원인: 빌드가 거부한 slice 수는 그 진단 코드(0 아님)이고, 열기·형·풀기 실패는 0이다.
        const uint64 cause = DiagnosticCause(result, IgnisDiagnosticCode::ReferencedTextureMissing);
        if (which == Case::SkySlices) {
            CHECK(cause != 0);
            CHECK(cause != ~uint64{0});
        } else {
            CHECK(cause == 0);
        }
    }
}

// 14.8.7절: 합성 참조(compositeTexture)가 있는 텍스처는 같은 설정 BuildTexture의 합성을 거친
// 값이다. 참조 원본은 에디터 패키지 집합이 연 다른 패키지에 있다. 기대값은 같은
// 준비(PrepareTextureBuild· DescribeTextureComposite)로 BuildTextureLinear를 직접 돌린 첫 채널이다.
// 법선이 바둑판이면 roughness가 바뀌어 원본 R과 다르다.
TEST(BakeSceneExtract_CompositeTexture) {
    constexpr StringView NormalPath = "/Game/Ignis/CompositeNormal";
    constexpr uint64 NormalVariant = 2;
    // 법선 (±0.6, 0, 0.8)을 [0, 1]로 담은 값이다.
    const LinearColor plus(0.8f, 0.5f, 0.9f, 1.0f);
    const LinearColor minus(0.2f, 0.5f, 0.9f, 1.0f);
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Array<LinearColor> normals(fixture.env.allocator);
    for (uint32 y = 0; y < IesSize; ++y) {
        for (uint32 x = 0; x < IesSize; ++x) {
            REQUIRE(normals.TryPushBack((x + y) % 2 == 0 ? plus : minus).IsOk());
        }
    }

    BakeTestTextureSpec normalSpec;
    normalSpec.path = NormalPath;
    normalSpec.variant = NormalVariant;
    normalSpec.cube = false;
    normalSpec.plainTexture2D = true;
    normalSpec.size = IesSize;
    normalSpec.slices = 1;
    normalSpec.texels = normals.View();
    auto normal = MakeBakeTestTexture(fixture.set, Seed, normalSpec);
    REQUIRE(static_cast<bool>(normal));
    const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(texels));
    REQUIRE(static_cast<bool>(ies));

    ObjectRegistry& registry = fixture.set.Registry();
    const ObjectAccessContext access = fixture.set.Access();
    auto normalPackage = fixture.set.Open(normal.Value());
    REQUIRE(static_cast<bool>(normalPackage));
    auto normalObject = registry.FindChild(access, normalPackage.Value(), "");
    REQUIRE(static_cast<bool>(normalObject));
    auto iesPackage = fixture.set.Open(ies.Value());
    REQUIRE(static_cast<bool>(iesPackage));
    auto iesObject = registry.FindChild(access, iesPackage.Value(), "");
    REQUIRE(static_cast<bool>(iesObject));
    {
        auto borrowed = registry.ResolveForWrite<Texture>(access, iesObject.Value());
        REQUIRE(static_cast<bool>(borrowed));
        auto texture = borrowed.Value().Get();
        REQUIRE(static_cast<bool>(texture));
        REQUIRE(registry
                    .SetReference(access, iesObject.Value(), texture.Value()->compositeTexture,
                                  normalObject.Value())
                    .IsOk());
        texture.Value()->compositeTextureMode = TextureCompositeMode::NormalRoughnessToRed;
    }

    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    REQUIRE(result.scene.lights.Size() == 1);
    REQUIRE(result.scene.lights[0].iesProfile.HasValue());
    const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();

    // 기대값: 같은 준비로 직접 빌드한다.
    TextureBuildPreparation prepared;
    REQUIRE(PrepareTextureBuild(fixture.env.allocator, registry, access, iesObject.Value(),
                                fixture.profile, prepared)
                .IsOk());
    REQUIRE(prepared.settings.compositeMode == TextureCompositeMode::NormalRoughnessToRed);
    REQUIRE(DescribeTextureComposite(registry, access, prepared).IsOk());
    REQUIRE(prepared.settings.compositeMode == TextureCompositeMode::NormalRoughnessToRed);
    Array<uint8> sourceBytes(fixture.env.allocator);
    Array<uint8> compositeBytes(fixture.env.allocator);
    {
        auto iesBorrow = registry.Resolve<Package>(access, iesPackage.Value());
        REQUIRE(static_cast<bool>(iesBorrow));
        auto iesValue = iesBorrow.Value().Get();
        REQUIRE(static_cast<bool>(iesValue));
        auto textureBorrow = registry.Resolve<Texture>(access, iesObject.Value());
        REQUIRE(static_cast<bool>(textureBorrow));
        auto textureValue = textureBorrow.Value().Get();
        REQUIRE(static_cast<bool>(textureValue));
        auto read = iesValue.Value()->BulkBytes(textureValue.Value()->source.bulk);
        REQUIRE(static_cast<bool>(read));
        REQUIRE(sourceBytes.TryAppend(read.Value()).IsOk());
        auto normalBorrow = registry.Resolve<Package>(access, normalPackage.Value());
        REQUIRE(static_cast<bool>(normalBorrow));
        auto normalValue = normalBorrow.Value().Get();
        REQUIRE(static_cast<bool>(normalValue));
        auto composite = normalValue.Value()->BulkBytes(prepared.compositeBulk);
        REQUIRE(static_cast<bool>(composite));
        REQUIRE(compositeBytes.TryAppend(composite.Value()).IsOk());
    }

    TextureBuildResult built(fixture.env.allocator);
    const TextureCompositeSource compositeSource{compositeBytes.View()};
    REQUIRE(BuildTextureLinear(fixture.env.allocator, prepared.settings, sourceBytes.View(), built,
                               {}, &compositeSource)
                .IsOk());
    REQUIRE(!built.mips.IsEmpty());
    constexpr usize TexelFloats = 4;
    const TextureBuiltMip& first = built.mips[0];
    REQUIRE(first.bytes.Size() == texels.Size() * TexelFloats * sizeof(float));
    REQUIRE(profile.values.Size() == texels.Size());
    bool changed = false;
    for (usize index = 0; index < texels.Size(); ++index) {
        float expected = 0.0f;
        memcpy(&expected, first.bytes.Data() + index * TexelFloats * sizeof(float), sizeof(float));
        CHECK(profile.values[index] == expected);
        changed = changed || !Near(expected, texels[index].r);
    }

    CHECK(changed);
}

// 14.8.7절: 면 경계·꼭짓점은 이웃 면과 섞인다(D3D10 이후 cube 표본). 원본 한 변 4·목표 8이면
// +X 면 texel (0, 0)의 bilinear 네 자리는 (−1, −1)·(0, −1)·(−1, 0)·(0, 0)이고 무게는 1/16·3/16·
// 3/16·9/16이다. +X의 왼쪽(u < −1)은 +Z, 위쪽(v < −1)은 +Y이고, 꼭짓점은 세 면 평균이다.
TEST(BakeSceneExtract_SkySeamlessEdges) {
    constexpr uint32 Source = 4;
    constexpr uint32 Target = 8;
    constexpr usize PlusX = 0;
    constexpr usize PlusY = 2;
    constexpr usize PlusZ = 4;
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> texels = SolidCube(fixture.env.allocator, Source);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, Source));
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(Target)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.scene.sky.HasValue());
    const BakeSky& sky = result.scene.sky.Value();
    REQUIRE(sky.resolution == Target);
    const LinearColor& self = FaceColors[PlusX];
    const LinearColor& up = FaceColors[PlusY];
    const LinearColor& left = FaceColors[PlusZ];
    constexpr float Corner = 1.0f / 16.0f;
    constexpr float Side = 3.0f / 16.0f;
    constexpr float Center = 9.0f / 16.0f;
    const auto expected = [&](float a, float b, float c) noexcept {
        return Corner * (a + b + c) / 3.0f + Side * b + Side * c + Center * a;
    };

    const LinearColor& texel = sky.faces[0];
    CHECK(Near(texel.r, expected(self.r, up.r, left.r), HalfTolerance));
    CHECK(Near(texel.g, expected(self.g, up.g, left.g), HalfTolerance));
    CHECK(Near(texel.b, expected(self.b, up.b, left.b), HalfTolerance));
    CHECK(texel.a == 1.0f);
}

// 14.8.7절: 하반구 검정(lowerHemisphereIsBlack)이면 z < 0 방향 texel이 하반구 색이다(−Z 면 전부,
// +Z 면은 그대로). 색 a = 0.5면 반씩 섞인다(UE lerp(rgb, Lower.rgb, Lower.a)).
TEST(BakeSceneExtract_SkyLowerHemisphere) {
    constexpr usize PlusZ = 4;
    constexpr usize MinusZ = 5;
    const LinearColor lower(0.25f, 0.5f, 1.0f, 1.0f);
    for (const float alpha : {1.0f, 0.5f}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        const LinearColor color(lower.r, lower.g, lower.b, alpha);
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize), true, color));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        const LinearColor& source = FaceColors[MinusZ];
        const LinearColor mixed(source.r + (lower.r - source.r) * alpha,
                                source.g + (lower.g - source.g) * alpha,
                                source.b + (lower.b - source.b) * alpha, 1.0f);
        CHECK(FaceIs(sky, MinusZ, mixed));
        CHECK(FaceIs(sky, PlusZ, FaceColors[PlusZ]));
    }
}

// 14.8.7절: 빌드 값이다 — 보정(adjustBrightness)이 반영되고, LOD 편향이 켜져도 한 변이 줄지
// 않으며(쿠킹 편향 제외 — UE 에디터 자원), maxTextureSize는 반영된다. 편향·최대 크기는 바둑판
// 원본으로 본다 — 목표 한 변이 원본과 같으면 첫 mip이 그대로일 때 texel 값이 0·1이고, 반으로
// 줄었으면(상자 축소) 모두 0.5다.
TEST(BakeSceneExtract_TextureBuildValues) {
    enum class Case : uint8 {
        Brightness,
        LodBias,
        MaxSize
    };

    constexpr float Brightness = 0.5f;
    constexpr int32 Bias = 1;
    constexpr int32 MaxSize = SkySize / 2;
    for (const Case which : {Case::Brightness, Case::LodBias, Case::MaxSize}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const bool solid = which == Case::Brightness;
        const Array<LinearColor> texels = solid ? SolidCube(fixture.env.allocator, SkySize)
                                                : CheckerCube(fixture.env.allocator, SkySize);
        BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
        spec.adjustBrightness = which == Case::Brightness ? Brightness : 1.0f;
        spec.lodBias = which == Case::LodBias ? Bias : 0;
        spec.maxTextureSize = which == Case::MaxSize ? MaxSize : 0;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(cube));
        // 목표 한 변은 원본과 같다.
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        REQUIRE(sky.resolution == SkySize);
        // 면 가운데 texel(이웃 면과 섞이지 않는 자리)을 본다. (x + y)가 짝수·홀수인 두 자리다.
        const usize even = (SkySize / 2) * SkySize + SkySize / 2;
        const usize odd = even + 1;
        if (solid) {
            const LinearColor& source = FaceColors[0];
            CHECK(
                NearColor(sky.faces[even], LinearColor(source.r * Brightness, source.g * Brightness,
                                                       source.b * Brightness, 1.0f)));
            continue;
        }

        const bool halved = which == Case::MaxSize;
        constexpr float Mixed = 0.5f;
        const float evenValue = halved ? Mixed : 0.0f;
        const float oddValue = halved ? Mixed : 1.0f;
        CHECK(NearColor(sky.faces[even], LinearColor(evenValue, evenValue, evenValue, 1.0f)));
        CHECK(NearColor(sky.faces[odd], LinearColor(oddValue, oddValue, oddValue, 1.0f)));
    }
}

// 14.8.7절: 원본 형식 범위다 — HDR_F32(32F) 하늘의 65504 초과는 잘리지 않고(UE 렌더러 배율
// 되돌림), 16F(HDR) 하늘은 [0, 65504]로 잘린다. 음수는 0이다.
TEST(BakeSceneExtract_SkyHdrRange) {
    constexpr float Huge = 131072.0f;
    for (const bool singleFloat : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        Array<LinearColor> texels(fixture.env.allocator);
        for (usize index = 0; index < CubeFaces * SkySize * SkySize; ++index) {
            REQUIRE(texels.TryPushBack(LinearColor(Huge, -1.0f, 1.0f, 1.0f)).IsOk());
        }

        BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
        spec.compression =
            singleFloat ? TextureCompressionSettings::HDR_F32 : TextureCompressionSettings::HDR;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(cube));
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        REQUIRE(result.scene.sky.HasValue());
        const LinearColor& texel = result.scene.sky.Value().faces[0];
        CHECK(Near(texel.r, singleFloat ? Huge : 65504.0f, Huge * HalfTolerance));
        CHECK(texel.g == 0.0f);
        CHECK(Near(texel.b, 1.0f, HalfTolerance));
        CHECK(texel.a == 1.0f);
    }
}

// 14.8.7절: IES 밝기다 — iesBrightness가 에셋 brightness·textureMultiplier이고, 같은 IES 에셋을
// 쓰는 광원은 같은 테이블이다. Directional에 IES면 밝기만 있고 테이블은 없다(UE GPU Lightmass 방향
// 광원은 IES 모양을 쓰지 않는다).
TEST(BakeSceneExtract_IesBrightness) {
    constexpr float Brightness = 1500.0f;
    constexpr float Multiplier = 2.0f;
    struct Case {
        BakeLightType type;
        // 풀 수 없는 쿠킹 형식(R8Sint)인지다 — Directional은 텍스처를 빌드·풀지 않으므로
        // IGN030·IGN023이 없다(14.8.4절 IES).
        bool undecodable;
    };

    for (const Case which :
         {Case{BakeLightType::Rect, false}, Case{BakeLightType::Directional, false},
          Case{BakeLightType::Directional, true}}) {
        const BakeLightType type = which.type;
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.light = type;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec spec = IesSpec(texels);
        spec.iesBrightness = Brightness;
        spec.iesTextureMultiplier = Multiplier;
        if (which.undecodable) {
            spec.cooked = true;
            spec.cookedFormat = graphics::PixelFormat::R8Sint;
        }

        auto ies = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(ies));
        REQUIRE(fixture.UseIes(ies.Value()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 0);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
        REQUIRE(result.scene.lights.Size() == 1);
        const BakeLight& light = result.scene.lights[0];
        REQUIRE(light.iesBrightness.HasValue());
        CHECK(light.iesBrightness.Value().brightness == Brightness);
        CHECK(light.iesBrightness.Value().textureMultiplier == Multiplier);
        CHECK(light.iesProfile.HasValue() == (type != BakeLightType::Directional));
    }
}

// 14.8.7절: IES에 TextureLightProfile이 아닌 Texture2D·cube 크기 상한을 넘는 cubemapResolution은
// IGN030이다. profile이 null이면 InvalidArgument다.
TEST(BakeSceneExtract_TextureLimits) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        // 6 t² × 16 byte가 4 GiB를 넘는 한 변이다.
        constexpr int32 TooLarge = 8192;
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, TooLarge));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::ReferencedTextureMissing, 1,
                            IgnisDiagnosticSeverity::Error, fixture.KeyOf(fixture.box.sky)));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec spec = IesSpec(texels);
        spec.plainTexture2D = true;
        auto plain = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(plain));
        REQUIRE(fixture.UseIes(plain.Value()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::ReferencedTextureMissing, 2,
                            IgnisDiagnosticSeverity::Error, fixture.KeyOf(fixture.box.light)));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        BakeExtractOptions options;
        options.packages = &fixture.set;
        BakeExtractResult result;
        auto extracted = ExtractBakeScene(fixture.GetWorld(), options, result);
        REQUIRE(!extracted);
        CHECK(extracted.Error() == ErrorCode::InvalidArgument);
    }
}

// 14.8.7절: scheduler가 있으면 텍스처 단위로 나눠 돌고 결과는 없을 때와 같다.
TEST(BakeSceneExtract_TextureScheduler) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> cubeTexels = PositionCube(fixture.env.allocator, SkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(cubeTexels, SkySize));
    REQUIRE(static_cast<bool>(cube));
    const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(iesTexels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseSkyCube(cube.Value(), QuarterTurn, static_cast<int32>(SmallSkyTarget)));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    REQUIRE(workers.Start(config));
    BakeExtractOptions parallel;
    parallel.packages = &fixture.set;
    parallel.profile = &fixture.profile;
    parallel.scheduler = &workers;
    BakeExtractResult split;
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), parallel, split).IsOk());
    REQUIRE(workers.Shutdown());
    REQUIRE(serial.scene.sky.HasValue() && split.scene.sky.HasValue());
    const Array<LinearColor>& a = serial.scene.sky.Value().faces;
    const Array<LinearColor>& b = split.scene.sky.Value().faces;
    REQUIRE(a.Size() == b.Size());
    bool same = true;
    for (usize index = 0; index < a.Size() && same; ++index) {
        same = a[index] == b[index];
    }

    CHECK(same);
    REQUIRE(split.scene.lights.Size() == 1 && split.scene.lights[0].iesProfile.HasValue());
    const Array<float>& serialIes = serial.scene.lights[0].iesProfile.Value().values;
    const Array<float>& splitIes = split.scene.lights[0].iesProfile.Value().values;
    REQUIRE(serialIes.Size() == splitIes.Size());
    for (usize index = 0; index < serialIes.Size(); ++index) {
        CHECK(serialIes[index] == splitIes[index]);
    }
}

// 14.8.7절: 추출한 Cornell box(하늘 cube·IES 포함)를 WriteBakeScene → ReadBakeScene하면 같은
// 장면이다(revision이 같다 — IG3c 파일과 IG3d 추출 연결).
TEST(BakeSceneExtract_SceneFileRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> cubeTexels = SolidCube(fixture.env.allocator, SkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(cubeTexels, SkySize));
    REQUIRE(static_cast<bool>(cube));
    const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(iesTexels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseSkyCube(cube.Value(), QuarterTurn, static_cast<int32>(SkySize)));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);

    Array<uint8> bytes(fixture.env.allocator);
    REQUIRE(WriteBakeScene(result.scene, bytes).IsOk());
    BakeScene loaded(fixture.env.allocator);
    REQUIRE(ReadBakeScene(bytes.View(), loaded).IsOk());
    auto revision = BakeSceneRevision(loaded);
    REQUIRE(static_cast<bool>(revision));
    CHECK(revision.Value() == RevisionOf(result));
    CHECK(loaded.instances.Size() == CornellInstances);
    REQUIRE(loaded.sky.HasValue());
    CHECK(loaded.sky.Value().resolution == SkySize);
    REQUIRE(loaded.lights.Size() == 1);
    CHECK(loaded.lights[0].iesProfile.HasValue());
}

namespace {

// ISM 시험 자리(cm — Cornell box에서 +X로 멀리)와 인스턴스 축척·지역 자리다. 셋째 인스턴스는
// X 축척이 음수(거울)다.
constexpr Vec3d IsmLocation(3000.0, 0.0, 0.0);
constexpr double IsmScale = 10.0;
constexpr usize IsmInstanceCount = 3;
constexpr Vec3d IsmOffsets[IsmInstanceCount] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0),
                                                Vec3d(0.0, 100.0, 0.0)};
constexpr usize MirroredInstance = 2;

// 비균일 scale 컴포넌트(X 2배) 아래 yaw 45° 인스턴스의 손 계산 행렬이다. 곱의 행은
// X = (2c, s, 0), Y = (−2s, c, 0)(c = s = √½)이고, Gram-Schmidt가 Y −= (Y·X / X·X)X = Y + 0.6X로
// shear를 없앤다: X = (√2, √½, 0), Y = (−0.4√2, 1.6√½, 0), Z = (0, 0, 1).
constexpr double ShearYaw = 45.0;
constexpr Vec3d ShearComponentScale(2.0, 1.0, 1.0);
constexpr float Sqrt2 = 1.41421356f;
constexpr float SqrtHalf = 0.70710678f;
constexpr float ShearAxisYX = -0.4f * Sqrt2;
constexpr float ShearAxisYY = 1.6f * SqrtHalf;

// ISM 시험의 다른 메시(원본 LOD 둘 — LOD마다 라이트맵, 공유가 아님)다.
constexpr StringView LodMeshPath = "/Game/Ignis/LodCube";
constexpr uint64 LodMeshVariant = 2;
constexpr uint32 LodMeshLods = 2;

// ISM 인스턴스 지역 변환이다.
void IsmTransforms(Transform (&out)[IsmInstanceCount]) noexcept {
    for (usize index = 0; index < IsmInstanceCount; ++index) {
        const double scaleX = index == MirroredInstance ? -IsmScale : IsmScale;
        out[index] =
            Transform(Quatd::Identity(), IsmOffsets[index], Vec3d(scaleX, IsmScale, IsmScale));
    }
}

Span<const Transform> IsmSpan(const Transform (&instances)[IsmInstanceCount]) noexcept {
    return Span<const Transform>(instances, IsmInstanceCount);
}

// 키와 subIndex의 인스턴스다(LOD 무관 — 첫 것).
const BakeInstance* FindSubInstance(const BakeExtractResult& result, const LightBakeKey& key,
                                    uint32 subIndex) noexcept {
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == key && instance.subIndex == subIndex) {
            return &instance;
        }
    }

    return nullptr;
}

} // namespace

// 14.8.7절 IG3e1: ISM 인스턴스 셋은 가림 인스턴스 셋(subIndex 0–2, LOD 0, OccluderOnly, 할당 없음,
// 변환 = 인스턴스 × 컴포넌트, 메시는 Static 메시와 공유)이고 IGN010 detail 1이 하나다. 거울
// 인스턴스만 NegativeDeterminant다. 원점은 인스턴스 경계를 따르고, Static 메시의 할당·진단은
// 그대로다.
TEST(BakeSceneExtract_IsmOccluders) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult baseline;
    REQUIRE(fixture.Extract(baseline).IsOk());

    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle ism = fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances));
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances + IsmInstanceCount);
    CHECK(result.scene.allocations.Size() == baseline.scene.allocations.Size());
    CHECK(result.scene.meshes.Size() == baseline.scene.meshes.Size());
    CHECK(result.diagnostics.Size() == baseline.diagnostics.Size() + 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) ==
          CountCode(baseline, IgnisDiagnosticCode::LightmapUvOverlap));

    const LightBakeKey key = fixture.KeyOf(ism);
    CHECK(InstanceCount(result, key) == IsmInstanceCount);
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 1);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, key));
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    const Vec3d origin = result.scene.origin;
    for (uint32 index = 0; index < IsmInstanceCount; ++index) {
        const BakeInstance* instance = FindSubInstance(result, key, index);
        REQUIRE(instance != nullptr);
        CHECK(instance->lod == 0);
        CHECK(HasFlag(*instance, BakeInstanceFlags::OccluderOnly));
        CHECK(HasFlag(*instance, BakeInstanceFlags::CastShadow));
        CHECK(!HasFlag(*instance, BakeInstanceFlags::ForceVolumetric));
        CHECK(instance->allocation == BakeNoAllocation);
        CHECK(instance->mesh == floor->mesh);
        CHECK(HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant) ==
              (index == MirroredInstance));
        const Vec3d world = IsmLocation + IsmOffsets[index];
        CHECK(NearVector(instance->localToWorld.translation, static_cast<float>(world.x - origin.x),
                         static_cast<float>(world.y - origin.y),
                         static_cast<float>(world.z - origin.z)));
        const float scaleX = static_cast<float>(index == MirroredInstance ? -IsmScale : IsmScale);
        CHECK(NearVector(instance->localToWorld.axisX, scaleX, 0.0f, 0.0f));
        CHECK(NearVector(instance->localToWorld.axisZ, 0.0f, 0.0f, static_cast<float>(IsmScale)));
    }

    // 멀리 둔 인스턴스로 경계 상자가 +X로 넓어져 원점이 움직인다.
    CHECK(result.scene.origin.x > baseline.scene.origin.x);
}

// 14.8.7절 IG3e1: 행렬식은 인스턴스 world 행렬로 정한다(컴포넌트 −1 × 인스턴스 −1은 거울 아님),
// 비균일 scale 컴포넌트 아래 회전 인스턴스는 곱 → Gram-Schmidt 값이고, 컴포넌트 플래그가
// 인스턴스로 옮겨지며, 여러 LOD 메시의 ISM도 인스턴스마다 LOD 0 하나다.
TEST(BakeSceneExtract_IsmMatricesAndFlags) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    // 컴포넌트 X 축척 −1: 셋째(인스턴스 −1)는 거울이 아니고 나머지는 거울이다.
    const ObjectHandle mirrored =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                         ComponentMobility::Static, Vec3d(-1.0, 1.0, 1.0));
    const Transform rotated[] = {Transform(Rotator<double>(0.0, ShearYaw, 0.0).ToQuaternion(),
                                           Vec3d(0.0, 0.0, 0.0), Vec3d::One())};
    const ObjectHandle sheared =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, Span<const Transform>(rotated, 1),
                         ComponentMobility::Static, ShearComponentScale);
    BakeTestMeshSpec spec;
    spec.path = LodMeshPath;
    spec.variant = LodMeshVariant;
    spec.sourceLods = LodMeshLods;
    auto lodMesh = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(lodMesh));
    const ObjectHandle lods =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                         ComponentMobility::Static, Vec3d::One(), lodMesh.Value());
    REQUIRE(!mirrored.IsNull());
    REQUIRE(!sheared.IsNull());
    REQUIRE(!lods.IsNull());
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        lods, [](InstancedStaticMeshComponent& ism) noexcept { ism.SetCastShadow(false); }));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    const LightBakeKey mirroredKey = fixture.KeyOf(mirrored);
    for (uint32 index = 0; index < IsmInstanceCount; ++index) {
        const BakeInstance* instance = FindSubInstance(result, mirroredKey, index);
        REQUIRE(instance != nullptr);
        CHECK(HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant) ==
              (index != MirroredInstance));
    }

    const BakeInstance* shear = FindSubInstance(result, fixture.KeyOf(sheared), 0);
    REQUIRE(shear != nullptr);
    CHECK(NearVector(shear->localToWorld.axisX, Sqrt2, SqrtHalf, 0.0f));
    CHECK(NearVector(shear->localToWorld.axisY, ShearAxisYX, ShearAxisYY, 0.0f));
    CHECK(NearVector(shear->localToWorld.axisZ, 0.0f, 0.0f, 1.0f));
    CHECK(Near(Dot(shear->localToWorld.axisX, shear->localToWorld.axisY), 0.0f));

    const LightBakeKey lodKey = fixture.KeyOf(lods);
    CHECK(InstanceCount(result, lodKey) == IsmInstanceCount);
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == lodKey) {
            CHECK(instance.lod == 0);
            CHECK(!HasFlag(instance, BakeInstanceFlags::CastShadow));
        }
    }

    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 3);
}

// 14.8.7절 IG3e1: 인스턴스 0개·Movable·보이지 않는·숨긴 Actor의 ISM은 빠지고, Movable +
// ForceSurface는 들어가며, 굽기 집합 밖 ISM은 가림 인스턴스가 있고 IGN010이 없다. override 해상도가
// −1이어도 IGN004로 막지 않는다.
TEST(BakeSceneExtract_IsmInclusion) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    auto other = world.CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle level = fixture.scene.level;
    const ObjectHandle empty = fixture.SpawnIsm(level, IsmLocation, Span<const Transform>());
    const ObjectHandle movable =
        fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances), ComponentMobility::Movable);
    const ObjectHandle forced =
        fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances), ComponentMobility::Movable);
    const ObjectHandle invisible = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle hidden = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle badResolution = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle outside = fixture.SpawnIsm(other.Value(), IsmLocation, IsmSpan(instances));
    for (const ObjectHandle made :
         {empty, movable, forced, invisible, hidden, badResolution, outside}) {
        REQUIRE(!made.IsNull());
    }

    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        forced, [](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetLightmapType(LightmapType::ForceSurface);
        }));
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        invisible, [](InstancedStaticMeshComponent& ism) noexcept { ism.SetVisibility(false); }));
    auto owner = world.With<InstancedStaticMeshComponent>(
        hidden, [](InstancedStaticMeshComponent& ism) noexcept { return ism.GetOwner(); });
    REQUIRE(static_cast<bool>(owner));
    REQUIRE(fixture.Edit<Actor>(
        owner.Value(), [](Actor& actor) noexcept { return actor.SetActorHiddenInGame(true); }));
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        badResolution,
        [](InstancedStaticMeshComponent& ism) noexcept { ism.SetOverrideLightMapRes(true); }));
    REQUIRE(fixture.RawWriteIntOn<InstancedStaticMeshComponent>(
        badResolution, "overriddenLightMapRes", NegativeResolution));

    const ObjectHandle levels[] = {level};
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result, levels).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapResolutionOutOfRange) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(empty)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(movable)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(invisible)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(hidden)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(forced)) == IsmInstanceCount);
    CHECK(InstanceCount(result, fixture.KeyOf(badResolution)) == IsmInstanceCount);
    CHECK(InstanceCount(result, fixture.KeyOf(outside)) == IsmInstanceCount);
    const BakeInstance* occluder = FindSubInstance(result, fixture.KeyOf(outside), 0);
    REQUIRE(occluder != nullptr);
    CHECK(HasFlag(*occluder, BakeInstanceFlags::OccluderOnly));
    CHECK(occluder->allocation == BakeNoAllocation);
    // IGN010은 굽기 집합의 들어간 ISM 둘(forced·badResolution)만이다.
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 2);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(forced)));
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(badResolution)));
}

// 14.8.7절 IG3e1: ISM만 쓰는 메시의 원본이 없으면 IGN032(object = ISM)로 막고 인스턴스·IGN010이
// 없다.
TEST(BakeSceneExtract_IsmMeshSourceMissing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle ism = fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                                              ComponentMobility::Static, Vec3d::One(), MissingMesh);
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    const LightBakeKey key = fixture.KeyOf(ism);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::MeshSourceUnavailable, 1,
                        IgnisDiagnosticSeverity::Error, key));
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 0);
}

// 14.8.7절 IG3e1: Terrain component는 IG3e2 전에는 IGN010 detail 2 하나만 내고 인스턴스가 없다.
TEST(BakeSceneExtract_TerrainNotYetExtracted) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params;
    params.level = fixture.scene.level;
    auto terrain = world.SpawnActorDeferred<Terrain>(params);
    REQUIRE(static_cast<bool>(terrain));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(static_cast<bool>(component));
    REQUIRE(world.FinishSpawning(terrain.Value()).IsOk());
    REQUIRE(!world.IsPendingDestroy(component.Value()));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 1);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 2,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(component.Value())));
}

} // namespace bake_scene_extract_tests_file
