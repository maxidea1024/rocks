#pragma once

#include "../Private/Extract/Cache/BakeExtractCache.h"
#include "ExtractBothWays.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "IgnisTestMaterials.h"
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
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialModule.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Meta/GeneratedType.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ShaderCore/ShaderFormatFacts.h>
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

// 굽기 장면 추출 시험 환경이다(Docs/Design/Ignis 14.8.7·14.9.7절 — 시험 지원, 공개 헤더가 아니다):
// 에셋·World 타입, 메모리 프로젝트의 에디터 패키지 집합, 편집 World, 호스트 프로필(텍스처 빌드·
// 머티리얼 번역 형식), Cornell box 머티리얼과 결과 조회 함수. 추출 시험 파일들이 나눠 쓴다.
namespace rocks::ignis_extract_test {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;

inline constexpr uint64 Seed = 0x5eed;
inline constexpr uint64 OtherSeed = 0x5eee;
inline constexpr CornellBoxMaterials Materials{AssetId{Guid{0x4d41540000000000ull, 1}},
                                               AssetId{Guid{0x4d41540000000000ull, 2}},
                                               AssetId{Guid{0x4d41540000000000ull, 3}}};
// 집합 색인에 없는 메시 id다.
inline constexpr AssetId MissingMesh{Guid{0x4d495353494e4700ull, 1}};

// Cornell box 기본 개수다(벽 다섯·블록 둘).
inline constexpr usize CornellInstances = CornellWallCount + CornellBlockCount;

// 벽 바깥 면까지의 X 가운데(cm)다 — 원점 = floor(center + 이 값).
inline constexpr double BoundsCenterX = 5.0;

// 라이트맵 해상도 시험 값이다(setter가 거부하는 값 — 저장 데이터처럼 Raw로 쓴다).
inline constexpr int32 ZeroResolution = 0;
inline constexpr int32 SmallResolution = 2;
inline constexpr int32 NegativeResolution = -1;
inline constexpr int32 HugeResolution = 5000;

// 크기가 2의 거듭제곱이 아닌 packed 텍스처 크기다(IGN026).
inline constexpr int32 BadTextureSize = 1000;

// 광원 종류 시험 값이다.
inline constexpr float SpotInner = 20.0f;
inline constexpr float SpotOuter = 35.0f;
inline constexpr float PointRadius = 700.0f;

inline constexpr float Tolerance = 1.0e-3f;
// 텍스처 빌드 프로필 id다(호스트 에디터 — Windows).
inline constexpr StringView HostProfileId = "Windows";
// 머티리얼 번역 시험 형식이다(프로필 backend 하나·형식 하나 — 14.9.1절 IGD42).
inline constexpr StringView TestBackend = "D3D11";
inline constexpr StringView TestFormat = "TEST_PC";
inline constexpr uint32 TestFormatSamplers = 16;
// 시험 기본 머티리얼 패키지 경로다(엔진 기본 머티리얼 id를 쓰는 대역 — 메모리 프로젝트에는
// /Engine 마운트가 없다).
inline constexpr StringView DefaultMaterialPath = "/Game/Ignis/M_DefaultStandIn";
// 텍스처 scheduler 시험의 worker 수다.
inline constexpr uint32 TestWorkerCount = 4;

inline bool Near(float value, float expected, float tolerance = Tolerance) noexcept {
    const bool same = math::Abs(value - expected) <= tolerance;
    if (!same) {
        printf("  value %.9g, expected %.9g\n", static_cast<double>(value),
               static_cast<double>(expected));
    }

    return same;
}

inline bool NearVector(const Vec3& value, float x, float y, float z) noexcept {
    const bool near = Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
    if (!near) {
        printf("  vector (%g, %g, %g), expected (%g, %g, %g)\n", static_cast<double>(value.x),
               static_cast<double>(value.y), static_cast<double>(value.z), static_cast<double>(x),
               static_cast<double>(y), static_cast<double>(z));
    }

    return near;
}

inline bool HasFlag(const BakeInstance& instance, BakeInstanceFlags flag) noexcept {
    return (instance.flags & BakeInstanceFlagBit(flag)) != 0;
}

// 편집 World 하나다(끝에 Shutdown). subsystems는 World보다 오래 산다.
struct TestWorld {
    TestWorld(AssetEnv& env, uint64 context,
              Span<const WorldSubsystemType> subsystems = {}) noexcept {
        WorldDesc desc;
        desc.name = "IgnisExtract";
        desc.kind = WorldKind::Editor;
        desc.context = {0x49474e5857000000ull | context, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &env.names;
        desc.subsystems = subsystems;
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

// 머티리얼 번역 대상이다: 프로필 backend 하나 → 형식 하나, 그 형식 사실(14.9.1절).
inline bool BuildTestShaderProfile(Allocator& allocator, TargetProfile& profile,
                                   shader::ShaderFormatFacts& facts) noexcept {
    String backend(allocator);
    String key(allocator);
    String format(allocator);
    ShaderFormatList list(allocator);
    if (!backend.TryAssign(TestBackend) || !key.TryAssign(TestBackend) ||
        !format.TryAssign(TestFormat) || !list.formats.TryPushBack(Move(format)) ||
        !profile.graphicsBackends.TryPushBack(Move(backend)) ||
        !profile.shaderFormats.FindOrAdd(Move(key), Move(list))) {
        return false;
    }

    facts.platformClasses = shader::ShaderPlatformClassPc;
    facts.limits.samplers = TestFormatSamplers;
    return shader::SetShaderFormatFactsId(facts, TestFormat);
}

// Cornell box 색 머티리얼 셋과 빈 슬롯의 엔진 기본 머티리얼 대역이다.
inline bool MakeCornellMaterials(EditorPackageSet& set) noexcept {
    return MakeConstantLitMaterial(set, Materials.white, "/Game/Ignis/M_White", CornellWhite)
               .IsOk() &&
           MakeConstantLitMaterial(set, Materials.red, "/Game/Ignis/M_Red", CornellRed).IsOk() &&
           MakeConstantLitMaterial(set, Materials.green, "/Game/Ignis/M_Green", CornellGreen)
               .IsOk() &&
           MakeConstantLitMaterial(set, EngineDefaultSurfaceMaterialId, DefaultMaterialPath,
                                   CornellWhite)
               .IsOk();
}

// 시험 환경이다: 에셋·World 타입, 메모리 프로젝트(disk가 있으면 그 루트 — 저장 시험), 빈 hook
// 테이블로 연 에디터 패키지 집합, 편집 World 하나.
struct Fixture {
    explicit Fixture(const TempProject* disk = nullptr) noexcept
        : registered(RegisterWorldIntegrationTypes(env.modules).IsOk() &&
                     RegisterTerrainTypes(env.modules).IsOk() &&
                     RegisterMaterialTypes(env.modules).IsOk()),
          project(env.allocator, disk != nullptr ? disk->Root() : StringView(MemoryRoot)),
          hooks(env.allocator, env.types), set(env.allocator, SaveConfig(env, project, hooks)),
          scene(env, 1), profile(env.allocator) {
        ready = env.Ready() && registered && project.ready && project.files.Ready() &&
                project.Rebuild() && set.Initialize().IsOk() && scene.Ready() &&
                profile.id.TryAssign(HostProfileId).IsOk() &&
                BuildTestShaderProfile(env.allocator, profile, facts) && MakeCornellMaterials(set);
    }

    Span<const shader::ShaderFormatFacts> Formats() const noexcept {
        return Span<const shader::ShaderFormatFacts>(&facts, 1);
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

    // 이 환경의 추출 인자다(차례로 하고 기본 상한 — 시험이 필요한 것만 바꾼다). 보관은 넣지 않는다.
    BakeExtractOptions Options() noexcept {
        BakeExtractOptions options;
        options.packages = &set;
        options.profile = &profile;
        options.formats = Formats();
        options.savedInstances = savedInstances;
        return options;
    }

    Result<void> ExtractIn(TestWorld& target, BakeExtractResult& out,
                           Span<const ObjectHandle> levels = {}) noexcept {
        BakeExtractOptions options = Options();
        options.buildLevels = levels;
        return ExtractBothWays(*target.world, options, out, cache);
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
                          const Vec3d& scale = Vec3d::One(), AssetId useMesh = {},
                          bool transient = false) noexcept {
        World& world = GetWorld();
        SpawnParams params;
        params.level = level;
        params.transient = transient;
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
    // 텍스처 빌드·머티리얼 번역 프로필이다(호스트 에디터 — 결정 IGD41·IGD42).
    TargetProfile profile;
    shader::ShaderFormatFacts facts;
    // 이 환경의 추출들이 나눠 쓰는 보관이다(ExtractBothWays).
    BakeExtractCache cache;
    // 저장한 인스턴스의 소스 표다. 쓰는 시험이 넣는다.
    const SavedInstanceSourceRegistry* savedInstances = nullptr;
    AssetId mesh;
    CornellBoxScene box;
    bool ready = false;
};

// id 패키지의 대표 객체를 고치고, 에디터처럼 저장하지 않은 편집으로 표시한다.
template <typename T, typename Edit>
bool EditAsset(EditorPackageSet& packages, AssetId id, Edit&& edit) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto package = packages.Open(id);
    if (!package) {
        return false;
    }

    auto object = registry.FindChild(access, package.Value(), "");
    if (!object) {
        return false;
    }

    auto borrowed = registry.ResolveForWrite<T>(access, object.Value());
    if (!borrowed) {
        return false;
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return false;
    }

    edit(*value.Value());
    return packages.MarkDirty(id).IsOk();
}

template <typename T, typename Edit>
bool EditAsset(Fixture& fixture, AssetId id, Edit&& edit) noexcept {
    return EditAsset<T>(fixture.set, id, edit);
}

inline usize CountCode(const BakeExtractResult& result, IgnisDiagnosticCode code) noexcept {
    usize count = 0;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        count += diagnostic.code == code ? 1 : 0;
    }

    return count;
}

inline const BakeDiagnostic* FindCode(const BakeExtractResult& result,
                                      IgnisDiagnosticCode code) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) {
            return &diagnostic;
        }
    }

    return nullptr;
}

inline void PrintDiagnostics(const BakeExtractResult& result) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        printf("  IGN%03u detail %llu\n", static_cast<unsigned>(diagnostic.code),
               static_cast<unsigned long long>(diagnostic.detail));
    }
}

// 진단 하나가 code·detail·수준·object로 있는지다.
inline bool HasDiagnostic(const BakeExtractResult& result, IgnisDiagnosticCode code, uint64 detail,
                          IgnisDiagnosticSeverity severity, const LightBakeKey& object) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && diagnostic.detail == detail &&
            diagnostic.severity == severity && diagnostic.objectKey == object) {
            return true;
        }
    }

    return false;
}

inline const BakeInstance* FindInstance(const BakeExtractResult& result, const LightBakeKey& key,
                                        uint32 lod = 0) noexcept {
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == key && instance.lod == lod) {
            return &instance;
        }
    }

    return nullptr;
}

inline usize InstanceCount(const BakeExtractResult& result, const LightBakeKey& key) noexcept {
    usize count = 0;
    for (const BakeInstance& instance : result.scene.instances) {
        count += instance.key == key ? 1 : 0;
    }

    return count;
}

// 인스턴스의 할당 해상도다(없으면 0).
inline uint32 ResolutionOf(const BakeExtractResult& result, const BakeInstance& instance) noexcept {
    if (instance.allocation == BakeNoAllocation) {
        return 0;
    }

    return result.scene.allocations[instance.allocation].resolution;
}

// 인스턴스의 첫 머티리얼 조합 에셋이다.
inline AssetId FirstMaterialOf(const BakeExtractResult& result,
                               const BakeInstance& instance) noexcept {
    const uint32 combo = result.scene.instanceMaterials[instance.firstMaterial];
    return result.scene.materialCombos[combo].material;
}

inline ContentHash RevisionOf(const BakeExtractResult& result) noexcept {
    auto revision = BakeSceneRevision(result.scene);
    CHECK(static_cast<bool>(revision));
    return revision ? revision.Value() : ContentHash{};
}

} // namespace rocks::ignis_extract_test
