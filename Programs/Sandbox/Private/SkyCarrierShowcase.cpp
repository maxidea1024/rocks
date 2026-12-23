#include "SkyCarrierShowcase.h"
#include "SkyCarrierCourse.h"
#include "SkyCarrierHud.h"
#include "SkyCarrierLayout.h"
#include "SkyCarrierFlyby.h"
#include "SkyCarrierMotion.h"
#include "SkyCarrierMusic.h"
#include "SkyCarrierSound.h"
#include "SkyCarrierTour.h"
#include "SandboxSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Environment/DecalActor.generated.h>
#include <World/Environment/DecalActor.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Environment/VolumetricCloud.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrier{"Sandbox.SkyCarrier"};

// 항모 원점의 월드 위치다: 고도 3 km(대기·구름 층이 실제 고도로 계산된다).
constexpr rocks::Vec3d ShipOrigin(0.0, 0.0, 300000.0);

// 구름 층이다(km). 윗면은 머티리얼이 정한다: 아래쪽 1 km 남짓이 구름 바다이고 멀리서만 층
// 꼭대기까지 솟는다(M_CarrierClouds — 그 LayerBottom이 이 아래 끝과 같아야 한다).
constexpr float CloudBottomKilometers = 1.2f;
constexpr float CloudHeightKilometers = 2.8f;
constexpr float CloudTracingKilometers = 40.0f;
// 뭉게 형태의 옆면과 골에 그늘이 지는 표본 수와 거리다. 기본값(15 km에 10개)은 간격이 1.5 km라 수십
// m 굴곡의 그늘을 놓친다.
constexpr float CloudViewSampleScale = 8.0f;
constexpr float CloudShadowSampleScale = 2.4f;
constexpr float CloudShadowTracingKilometers = 4.0f;
// 구름이 배를 스쳐 뒤로 흐르는 속도(cm/s)다: M_CarrierClouds의 WindSpeed와 같아야 한다(그쪽은
// 무늬를 +X로 읽어 나가 구름이 -X로 간다). 다르면 구름 가장자리에 자국이 끌린다.
constexpr double CloudWindSpeed = 9000.0;

// 해: 낮은 각도의 햇빛이 판 이음새와 덕트 깊이를 드러낸다. 우현 앞쪽에서 비춘다.
constexpr double SunPitchDegrees = -17.0;
constexpr double SunYawDegrees = -128.0;
constexpr float SunIntensityLux = 10.0f;
// 해 원반 휘도 배율이다. 원반이 64000 상한 아래라야 가장자리를 부드럽게 깎는 식이 살아 있고, 번진
// 빛도 하늘을 덮지 않는다.
constexpr float SunDiskScale = 0.22f;
// 배 전체(218 m)와 갑판 그림자가 들어가는 그림자 거리(cm)다.
constexpr float SunShadowDistance = 60000.0f;
constexpr rocks::int32 SunShadowCascades = 4;
constexpr float SunShaftScale = 0.12f;
// 렌즈 플레어의 세기, 상의 크기(화면 폭 %), 상을 만드는 가장 낮은 밝기(노출 뒤 r + g + b)다. 해
// 원반이 아주 밝아 세기가 1이면 상이 하얗게 포화되어 불투명한 공처럼 보인다.
constexpr float LensFlareIntensity = 0.07f;
constexpr float LensFlareBokehSize = 8.0f;
constexpr float LensFlareThreshold = 8.0f;

// 화면에 보이는 회전 속도(도/초)다. 한 프레임에 무늬 간격의 절반 가까이 돌면 멈추거나 거꾸로 도는
// 것처럼 보이고 프레임 시간이 흔들릴 때마다 튄다. 그래서 30 fps에서도 간격의 1/3을 넘지 않게 둔다:
// 도는 팬은 날개 대신 흐린 덩어리 다섯(간격 72도), 드론 로터는 날개 다섯, 프로펠러는 셋(120도)이다.
// 위아래 팬은 반대로 돈다.
constexpr double LiftFanRate = 340.0;
constexpr double LifterFanRate = 480.0;
constexpr double DroneRotorRate = 700.0;
constexpr double PropellerRate = 1100.0;
// 1 m짜리 화염 메시를 늘리는 배율(길이, 너비, 높이 — m)이다.
constexpr rocks::Vec3d ShipFlameScale(30.0, 5.0, 4.2);
constexpr rocks::Vec3d FighterFlameScale(4.2, 1.0, 0.46);
constexpr rocks::Vec3d LifterFlameScale(3.6, 0.92, 0.92);
// 노즐에서 퍼져 나가며 뒤쪽 화면을 일그러뜨리는 아지랑이의 배율이다. 화염보다 훨씬 길다.
constexpr rocks::Vec3d ShipHazeScale(80.0, 6.0, 5.2);
constexpr rocks::Vec3d FighterHazeScale(17.0, 1.35, 0.95);
constexpr rocks::Vec3d LifterHazeScale(16.0, 1.5, 1.5);
constexpr rocks::StringView NoCollisionProfile = "NoCollision";

constexpr const char* ShipPath = "/Game/SkyCarrier/Meshes/SM_SkyCarrier";
constexpr const char* UpperFanPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Upper";
constexpr const char* LowerFanPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Lower";
// 도는 팬은 날개가 회전으로 흐려진 메시다.
constexpr const char* UpperFanSpinPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Upper_Spin";
constexpr const char* LowerFanSpinPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Lower_Spin";
constexpr const char* FighterPath = "/Game/SkyCarrier/Meshes/SM_CarrierFighter";
constexpr const char* ReconPath = "/Game/SkyCarrier/Meshes/SM_ReconDrone";
// 비행 중인 기체는 착륙 장치를 접은 메시다.
constexpr const char* FighterFlightPath = "/Game/SkyCarrier/Meshes/SM_CarrierFighter_Flight";
constexpr const char* ReconFlightPath = "/Game/SkyCarrier/Meshes/SM_ReconDrone_Flight";
constexpr const char* LifterPath = "/Game/SkyCarrier/Meshes/SM_AssaultLifter";
constexpr const char* LifterFlightPath = "/Game/SkyCarrier/Meshes/SM_AssaultLifter_Flight";
constexpr const char* PropellerPath = "/Game/SkyCarrier/Meshes/SM_ReconDrone_Propeller";
constexpr const char* StrikePath = "/Game/SkyCarrier/Meshes/SM_StrikeDrone";
constexpr const char* RotorPath = "/Game/SkyCarrier/Meshes/SM_StrikeDrone_Rotor";
constexpr const char* ShipFlamePath = "/Game/SkyCarrier/Meshes/SM_JetFlame_Ship";
constexpr const char* FighterFlamePath = "/Game/SkyCarrier/Meshes/SM_JetFlame_Fighter";
constexpr const char* ShipHazePath = "/Game/SkyCarrier/Meshes/SM_JetHaze_Ship";
constexpr const char* FighterHazePath = "/Game/SkyCarrier/Meshes/SM_JetHaze_Fighter";
constexpr const char* TurretPath = "/Game/SkyCarrier/Meshes/SM_CarrierTurret";
constexpr const char* TurretGunsPath = "/Game/SkyCarrier/Meshes/SM_CarrierTurret_Guns";
constexpr const char* RingAheadPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Ahead";
constexpr const char* RingNextPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Next";
constexpr const char* RingPassedPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Passed";
constexpr const char* HudLettersPath = "/Game/SkyCarrier/Textures/T_CourseHud";
constexpr const char* MusicPath = "/Game/SkyCarrier/Sounds/S_CarrierTheme";
constexpr const char* EmblemPath = "/Game/SkyCarrier/Materials/M_CarrierEmblem";
constexpr const char* CloudPath = "/Game/SkyCarrier/Materials/M_CarrierClouds";

// 고정 시점이다(`--showcase-focus` — 항모 기준 cm).
struct FocusView {
    rocks::StringView name;
    double eye[3];
    double target[3];
};

constexpr FocusView FocusViews[] = {
    {"wide", {22000.0, -17000.0, 4200.0}, {0.0, 0.0, 0.0}},
    {"front", {21000.0, 5000.0, 2600.0}, {0.0, 0.0, 0.0}},
    {"side", {1000.0, 23000.0, 1500.0}, {0.0, 0.0, 0.0}},
    {"stern", {-21000.0, 9000.0, 5200.0}, {0.0, 0.0, 0.0}},
    {"belly", {9500.0, 8500.0, -8500.0}, {-600.0, 1800.0, -700.0}},
    {"fan", {-300.0, 4900.0, 900.0}, {-1700.0, 3480.0, -300.0}},
    {"deck", {-900.0, 260.0, 190.0}, {600.0, 1100.0, 200.0}},
    {"lifter", {-700.0, 250.0, 230.0}, {-2250.0, 1500.0, 260.0}},
    // 해를 마주 보고 선체가 그 앞에 걸린다: 태양 원반, 햇살 줄기, 렌즈 효과를 확인한다.
    {"sun", {-13000.0, -20500.0, -1500.0}, {0.0, -3000.0, 2500.0}},
};

// 배와 기체에 붙는 소리의 음량과 음높이다. 음높이는 크기를 따른다: 배의 기관은 낮고 드론은 높다.
constexpr float ShipFanVolume = 0.42f;
constexpr float ShipDriveVolume = 1.5f;
constexpr float ShipDrivePitch = 0.55f;
constexpr float FighterVolume = 1.1f;
constexpr float FlybyVolume = 2.2f;
constexpr float LifterVolume = 1.3f;
constexpr float LifterPitch = 0.85f;
constexpr float LifterFanVolume = 0.8f;
constexpr float LifterFanPitch = 0.7f;
constexpr float StrikeVolume = 0.5f;
constexpr float ReconVolume = 0.6f;
constexpr float ReconPitch = 0.62f;
// 팬의 음높이다: 배율 1이 기준이고 작을수록 높다. 자리마다 조금씩 달라 울림이 겹치지 않는다.
constexpr double FanPitchPower = 0.55;
constexpr double FanPitchSpread = 0.012;
// 함수의 작은 팬 한 쌍은 가운데 한 자리에서 소리 낸다.
constexpr rocks::usize PairedFanStart = 8;

// 비행하는 기체다. 위치는 항모 기준 cm다.
enum class AircraftKind : rocks::uint8 {
    Fighter,
    Recon,
    Strike,
    Lifter
};

struct FlyingAircraft {
    AircraftKind kind;
    double center[3];
    double amplitude[3];
    double periodSeconds;
    double phase;
    bool followsPath;
    // 0보다 크면 부상 장면에서 항모와 함께 떠오르며 그만큼(초) 앞선다.
    double riseLead = 0.0;
};

constexpr FlyingAircraft FlyingAircrafts[] = {
    // 우현 편대(세 대)와 멀리 선회하는 두 대다.
    {AircraftKind::Fighter,
     {-1800.0, 9000.0, 2300.0},
     {420.0, 260.0, 90.0},
     19.0,
     0.00,
     false,
     2.4},
    {AircraftKind::Fighter,
     {-3700.0, 10900.0, 2050.0},
     {360.0, 240.0, 110.0},
     17.0,
     0.21,
     false,
     1.2},
    {AircraftKind::Fighter,
     {-3900.0, 7300.0, 2650.0},
     {380.0, 230.0, 100.0},
     21.0,
     0.47,
     false,
     1.8},
    {AircraftKind::Fighter, {0.0, 0.0, 9000.0}, {52000.0, 36000.0, 2200.0}, 62.0, 0.10, true},
    {AircraftKind::Fighter, {0.0, 0.0, 8400.0}, {51000.0, 34800.0, 2200.0}, 62.0, 0.087, true},
    // 정찰 드론은 넓고 느리게 돈다.
    {AircraftKind::Recon, {2000.0, 0.0, 5200.0}, {24000.0, 17000.0, 500.0}, 96.0, 0.62, true},
    // 호위 드론은 좌우현 가까이에서 떠다닌다.
    {AircraftKind::Strike, {2600.0, 6000.0, 700.0}, {240.0, 150.0, 60.0}, 13.0, 0.00, false, 0.8},
    {AircraftKind::Strike, {3300.0, 6700.0, 1000.0}, {200.0, 170.0, 70.0}, 15.0, 0.35, false, 1.0},
    {AircraftKind::Strike, {2000.0, -6100.0, 900.0}, {220.0, 160.0, 60.0}, 14.0, 0.60, false, 0.6},
    {AircraftKind::Strike, {8800.0, -4300.0, 500.0}, {230.0, 140.0, 80.0}, 12.0, 0.80, false, 0.5},
};

rocks::Vec3d Offset(const double (&value)[3]) noexcept {
    return rocks::Vec3d(value[0], value[1], value[2]);
}

rocks::Result<void> Fail(rocks::ErrorCode code) noexcept {
    return rocks::Result<void>::Failure(code);
}

// 로직 경로의 에셋이다. 없으면 Error 로그를 남기고 null id다(그 자리를 비운다).
rocks::AssetId FindAsset(const rocks::AssetManager& manager, const char* path) noexcept {
    auto found = manager.FindByPath(rocks::StringView(path));
    if (!found) {
        rocks::Log::Error(LogSkyCarrier,
                          "Sky carrier asset {Path} was not found ({Error}); its place stays empty "
                          "(cook Programs/Sandbox/SkyCarrierContent)",
                          path, rocks::ErrorCodeName(found.Error()));
        return rocks::AssetId{};
    }

    return found.Value();
}

rocks::Transform Placed(const rocks::Vec3d& location,
                        const rocks::Rotator<double>& rotation = rocks::Rotator<double>(),
                        double scale = 1.0) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = location;
    at.rotation = rotation.ToQuaternion();
    at.scale = rocks::Vec3d(scale, scale, scale);
    return at;
}

rocks::Result<rocks::ObjectHandle> RootOf(rocks::World& world, rocks::ObjectHandle actor) noexcept {
    return world.With<rocks::Actor>(
        actor, [](rocks::Actor& value) noexcept { return value.RootComponent(); });
}

// 움직이는 부품 하나를 둔다. parent가 있으면 at은 부모 기준이고 거기에 붙인다. 충돌은 끈다(게임
// 판정이 없는 장면이고 선체 메시가 크다). 메시가 없으면(null) 아무것도 두지 않고 null root다.
// rate가 0이 아니면 RotatingMovementComponent로 돌린다.
rocks::Result<rocks::ObjectHandle>
SpawnPart(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
          rocks::ObjectHandle parent = {},
          const rocks::Rotator<double>& rate = rocks::Rotator<double>()) noexcept {
    using Root = rocks::Result<rocks::ObjectHandle>;
    if (mesh.IsNull()) {
        return Root::Success(rocks::ObjectHandle{});
    }

    auto actor = world.SpawnActorDeferred<rocks::StaticMeshActor>(rocks::SpawnParams::At(at));
    if (!actor) {
        return Root::Failure(actor.Error());
    }

    auto root = RootOf(world, actor.Value());
    if (!root) {
        return root;
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::StaticMesh> reference(allocator);
    reference.asset = mesh;
    rocks::Result<void> set = world.With<rocks::StaticMeshComponent>(
        root.Value(), [&reference](rocks::StaticMeshComponent& component) noexcept {
            component.SetMobility(rocks::ComponentMobility::Movable);
            if (auto quiet = component.SetCollisionProfileName(NoCollisionProfile); !quiet) {
                return quiet;
            }

            return component.SetStaticMesh(reference);
        });
    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return Root::Failure(set.Error());
    }

    if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
        return Root::Failure(finished.Error());
    }

    if (!parent.IsNull()) {
        rocks::Result<void> attached = world.With<rocks::SceneComponent>(
            root.Value(), [parent](rocks::SceneComponent& component) noexcept {
                return component.AttachTo(parent);
            });
        if (!attached) {
            return Root::Failure(attached.Error());
        }
    }

    if (rate.pitch != 0.0 || rate.yaw != 0.0 || rate.roll != 0.0) {
        auto spin = world.AddComponent<rocks::RotatingMovementComponent>(actor.Value());
        if (!spin) {
            return Root::Failure(spin.Error());
        }

        rocks::Result<void> turning = world.With<rocks::RotatingMovementComponent>(
            spin.Value(), [&rate](rocks::RotatingMovementComponent& movement) noexcept {
                return movement.SetRotationRate(rate);
            });
        if (!turning) {
            return Root::Failure(turning.Error());
        }
    }

    return root;
}

// 선체 판에 찍는 비행대 문양 데칼이다. 배에 붙어 함께 움직인다.
rocks::Result<void> SpawnEmblems(rocks::World& world, const rocks::AssetManager& manager,
                                 rocks::ObjectHandle ship) noexcept {
    const rocks::AssetId material = FindAsset(manager, EmblemPath);
    if (material.IsNull()) {
        return rocks::Result<void>::Success();
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::Object> reference(allocator);
    reference.asset = material;
    for (const SkyCarrierEmblem& emblem : SkyCarrierEmblems) {
        auto actor = world.SpawnActorDeferred<rocks::DecalActor>();
        if (!actor) {
            return Fail(actor.Error());
        }

        auto root = RootOf(world, actor.Value());
        if (!root) {
            return Fail(root.Error());
        }

        const rocks::Vec3d location(emblem.x, emblem.y, emblem.z);
        const rocks::Rotator<double> rotation(emblem.pitch, emblem.yaw, emblem.roll);
        rocks::Result<void> set = world.With<rocks::DecalComponent>(
            root.Value(), [&](rocks::DecalComponent& decal) noexcept {
                decal.SetMobility(rocks::ComponentMobility::Movable);
                rocks::Result<void> result =
                    decal.SetDecalSize(rocks::Vec3d(emblem.depth, emblem.extent, emblem.extent));
                if (result) {
                    result = decal.SetMaterial(reference);
                }

                return result;
            });
        if (set) {
            set = world.FinishSpawning(actor.Value());
        }

        if (set) {
            set = world.With<rocks::SceneComponent>(
                root.Value(), [&](rocks::SceneComponent& component) noexcept {
                    rocks::Result<void> result = component.AttachTo(ship);
                    if (result) {
                        result = component.SetRelativeLocation(location);
                    }

                    if (result) {
                        result = component.SetRelativeRotation(rotation.ToQuaternion());
                    }

                    return result;
                });
        }

        if (!set) {
            return set;
        }
    }

    return rocks::Result<void>::Success();
}

struct Fleet {
    rocks::AssetId flame;
    rocks::AssetId haze;
    rocks::AssetId fighter;
    rocks::AssetId fighterFlight;
    rocks::AssetId recon;
    rocks::AssetId reconFlight;
    rocks::AssetId propeller;
    rocks::AssetId strike;
    rocks::AssetId rotor;
    rocks::AssetId lifter;
    rocks::AssetId lifterFlight;
    rocks::AssetId upperFan;
    rocks::AssetId lowerFan;
    rocks::AssetId upperFanSpin;
    rocks::AssetId lowerFanSpin;
};

// 노즐마다 화염이나 아지랑이 메시를 둔다. 그림자는 만들지 않는 반투명 재질이다.
template <rocks::usize Count>
rocks::Result<void> SpawnFlames(rocks::World& world, rocks::AssetId mesh,
                                const SkyCarrierOffset (&nozzles)[Count], const rocks::Vec3d& scale,
                                rocks::ObjectHandle parent) noexcept {
    for (const SkyCarrierOffset& nozzle : nozzles) {
        rocks::Transform at = Placed(rocks::Vec3d(nozzle.x, nozzle.y, nozzle.z));
        at.scale = scale;
        auto flame = SpawnPart(world, mesh, at, parent);
        if (!flame) {
            return Fail(flame.Error());
        }
    }

    return rocks::Result<void>::Success();
}

// 덕트마다 서로 반대로 도는 팬 한 쌍을 둔다. turnRate가 0이면 멈춰 있다.
template <rocks::usize Count>
rocks::Result<void> SpawnFans(rocks::World& world, rocks::AssetId upper, rocks::AssetId lower,
                              const SkyCarrierFan (&fans)[Count], rocks::ObjectHandle parent,
                              double turnRate) noexcept {
    for (const SkyCarrierFan& fan : fans) {
        const rocks::Rotator<double> rate(0.0, turnRate, 0.0);
        const rocks::Rotator<double> counter(0.0, -rate.yaw, 0.0);
        auto top = SpawnPart(world, upper,
                             Placed(rocks::Vec3d(fan.x, fan.y, fan.upperZ),
                                    rocks::Rotator<double>(), fan.upperScale),
                             parent, rate);
        auto bottom = SpawnPart(world, lower,
                                Placed(rocks::Vec3d(fan.x, fan.y, fan.lowerZ),
                                       rocks::Rotator<double>(), fan.lowerScale),
                                parent, counter);
        if (!top || !bottom) {
            return Fail(!top ? top.Error() : bottom.Error());
        }
    }

    return rocks::Result<void>::Success();
}

// 노즐마다 화염과 아지랑이를 둔다.
template <rocks::usize Count>
rocks::Result<void> SpawnExhaust(rocks::World& world, const Fleet& fleet,
                                 const SkyCarrierOffset (&nozzles)[Count],
                                 const rocks::Vec3d& flameScale, const rocks::Vec3d& hazeScale,
                                 rocks::ObjectHandle parent) noexcept {
    if (auto burning = SpawnFlames(world, fleet.flame, nozzles, flameScale, parent); !burning) {
        return burning;
    }

    return SpawnFlames(world, fleet.haze, nozzles, hazeScale, parent);
}

// 기체 하나와 그 프로펠러·로터·리프트 팬을 둔다. flying이면 로터가 돈다. 돌려주는 값은 기체 root다.
rocks::Result<rocks::ObjectHandle> SpawnAircraft(rocks::World& world, const Fleet& fleet,
                                                 AircraftKind kind, const rocks::Transform& at,
                                                 rocks::ObjectHandle parent, bool flying) noexcept {
    const rocks::AssetId body =
        kind == AircraftKind::Fighter  ? (flying ? fleet.fighterFlight : fleet.fighter)
        : kind == AircraftKind::Recon  ? (flying ? fleet.reconFlight : fleet.recon)
        : kind == AircraftKind::Strike ? fleet.strike
                                       : (flying ? fleet.lifterFlight : fleet.lifter);
    auto root = SpawnPart(world, body, at, parent);
    if (!root || root.Value().IsNull()) {
        return root;
    }

    if (kind == AircraftKind::Fighter && flying) {
        if (auto burning = SpawnExhaust(world, fleet, SkyCarrierFighterNozzles, FighterFlameScale,
                                        FighterHazeScale, root.Value());
            !burning) {
            return rocks::Result<rocks::ObjectHandle>::Failure(burning.Error());
        }
    }

    if (kind == AircraftKind::Lifter) {
        auto fitted = SpawnFans(world, flying ? fleet.upperFanSpin : fleet.upperFan,
                                flying ? fleet.lowerFanSpin : fleet.lowerFan, SkyCarrierLifterFans,
                                root.Value(), flying ? LifterFanRate : 0.0);
        if (fitted && flying) {
            fitted = SpawnExhaust(world, fleet, SkyCarrierLifterNozzles, LifterFlameScale,
                                  LifterHazeScale, root.Value());
        }

        if (!fitted) {
            return rocks::Result<rocks::ObjectHandle>::Failure(fitted.Error());
        }
    }

    if (kind == AircraftKind::Recon) {
        const SkyCarrierOffset& shaft = SkyCarrierReconPropeller;
        auto propeller =
            SpawnPart(world, fleet.propeller, Placed(rocks::Vec3d(shaft.x, shaft.y, shaft.z)),
                      root.Value(), rocks::Rotator<double>(0.0, 0.0, flying ? PropellerRate : 0.0));
        if (!propeller) {
            return propeller;
        }

        return root;
    }

    if (kind == AircraftKind::Strike) {
        // 네 로터는 이웃끼리 반대로 돈다.
        double turn = 1.0;
        for (const SkyCarrierOffset& hub : SkyCarrierStrikeRotors) {
            auto rotor = SpawnPart(
                world, fleet.rotor, Placed(rocks::Vec3d(hub.x, hub.y, hub.z)), root.Value(),
                rocks::Rotator<double>(0.0, flying ? DroneRotorRate * turn : 0.0, 0.0));
            if (!rotor) {
                return rotor;
            }

            turn = hub.y > 0.0f ? turn : -turn;
        }
    }

    return root;
}

template <rocks::usize Count>
rocks::Result<void> SpawnParked(rocks::World& world, const Fleet& fleet, AircraftKind kind,
                                const SkyCarrierSpot (&spots)[Count],
                                rocks::ObjectHandle ship) noexcept {
    for (const SkyCarrierSpot& spot : spots) {
        auto parked = SpawnAircraft(world, fleet, kind,
                                    Placed(rocks::Vec3d(spot.x, spot.y, spot.z),
                                           rocks::Rotator<double>(spot.pitch, spot.yaw, 0.0)),
                                    ship, false);
        if (!parked) {
            return Fail(parked.Error());
        }
    }

    return rocks::Result<void>::Success();
}

rocks::Result<void> AddSound(rocks::World& world, rocks::ObjectHandle sound,
                             const SkyCarrierSoundSource& source) noexcept {
    return world.With<SkyCarrierSound>(
        sound, [&source](SkyCarrierSound& value) noexcept { return value.AddSource(source); });
}

// 배의 부양 팬과 주 기관이다.
rocks::Result<void> AddShipSounds(rocks::World& world, rocks::ObjectHandle sound,
                                  rocks::ObjectHandle ship) noexcept {
    for (rocks::usize index = 0; index <= PairedFanStart; ++index) {
        const SkyCarrierFan& fan = SkyCarrierFans[index];
        const bool paired = index == PairedFanStart;
        const double detune = 1.0 + FanPitchSpread * (static_cast<double>(index % 5) - 2.0);
        SkyCarrierSoundSource source;
        source.root = ship;
        source.offset = rocks::Vec3d(fan.x, paired ? 0.0 : fan.y, (fan.upperZ + fan.lowerZ) * 0.5);
        source.volume = ShipFanVolume;
        source.pitch = static_cast<float>(
            detune * rocks::platform::PlatformMath::Pow(1.0 / fan.upperScale, FanPitchPower));
        if (auto added = AddSound(world, sound, source); !added) {
            return added;
        }
    }

    // 노즐은 좌현과 우현이 셋씩이다(SkyCarrierMainNozzles는 좌우를 번갈아 적는다).
    for (rocks::usize side = 0; side < 2; ++side) {
        SkyCarrierSoundSource source;
        source.kind = SkyCarrierSoundKind::Jet;
        source.root = ship;
        source.volume = ShipDriveVolume;
        source.pitch = ShipDrivePitch;
        double count = 0.0;
        for (rocks::usize index = side;
             index < sizeof(SkyCarrierMainNozzles) / sizeof(SkyCarrierMainNozzles[0]); index += 2) {
            const SkyCarrierOffset& nozzle = SkyCarrierMainNozzles[index];
            source.offset = source.offset + rocks::Vec3d(nozzle.x, nozzle.y, nozzle.z);
            count += 1.0;
        }

        source.offset = source.offset * (1.0 / count);
        if (auto added = AddSound(world, sound, source); !added) {
            return added;
        }
    }

    return rocks::Result<void>::Success();
}

// 나는 기체 하나의 소리다. ownAircraft는 투어에서 조종석이 실리는 강습기다.
rocks::Result<void> AddAircraftSound(rocks::World& world, rocks::ObjectHandle sound,
                                     AircraftKind kind, rocks::ObjectHandle root, float volume,
                                     bool ownAircraft = false) noexcept {
    SkyCarrierSoundSource source;
    source.root = root;
    source.volume = volume;
    source.ownAircraft = ownAircraft;
    if (kind == AircraftKind::Recon) {
        const SkyCarrierOffset& shaft = SkyCarrierReconPropeller;
        source.kind = SkyCarrierSoundKind::Rotor;
        source.offset = rocks::Vec3d(shaft.x, shaft.y, shaft.z);
        source.pitch = ReconPitch;
        return AddSound(world, sound, source);
    }

    if (kind == AircraftKind::Strike) {
        source.kind = SkyCarrierSoundKind::Rotor;
        source.offset = rocks::Vec3d(0.0, 0.0, SkyCarrierStrikeRotors[0].z);
        return AddSound(world, sound, source);
    }

    const SkyCarrierOffset& nozzle =
        kind == AircraftKind::Fighter ? SkyCarrierFighterNozzles[0] : SkyCarrierLifterNozzles[0];
    source.kind = SkyCarrierSoundKind::Jet;
    source.offset = rocks::Vec3d(nozzle.x, 0.0, nozzle.z);
    if (kind == AircraftKind::Fighter) {
        return AddSound(world, sound, source);
    }

    source.pitch = LifterPitch;
    if (auto added = AddSound(world, sound, source); !added) {
        return added;
    }

    const SkyCarrierFan& fan = SkyCarrierLifterFans[0];
    source.kind = SkyCarrierSoundKind::Rotor;
    source.offset = rocks::Vec3d(fan.x, 0.0, fan.upperZ);
    source.volume = LifterFanVolume;
    source.pitch = LifterFanPitch;
    return AddSound(world, sound, source);
}

// 포탑의 몸통을 배에, 포신을 몸통에 붙여 두고 motion이 겨누게 한다.
rocks::Result<void> SpawnTurrets(rocks::World& world, const rocks::AssetManager& manager,
                                 rocks::ObjectHandle ship, rocks::ObjectHandle motion) noexcept {
    const rocks::AssetId house = FindAsset(manager, TurretPath);
    const rocks::AssetId guns = FindAsset(manager, TurretGunsPath);
    if (house.IsNull() || guns.IsNull()) {
        return rocks::Result<void>::Success();
    }

    const SkyCarrierOffset& trunnion = SkyCarrierTurretTrunnion;
    for (const SkyCarrierTurret& turret : SkyCarrierTurrets) {
        auto body = SpawnPart(world, house,
                              Placed(rocks::Vec3d(turret.x, turret.y, turret.z),
                                     rocks::Rotator<double>(), turret.scale),
                              ship);
        if (!body) {
            return Fail(body.Error());
        }

        auto barrels = SpawnPart(
            world, guns, Placed(rocks::Vec3d(trunnion.x, trunnion.y, trunnion.z)), body.Value());
        if (!barrels) {
            return Fail(barrels.Error());
        }

        rocks::Result<void> added = world.With<SkyCarrierMotion>(
            motion, [&body, &barrels](SkyCarrierMotion& value) noexcept {
                return value.AddTurret(body.Value(), barrels.Value());
            });
        if (!added) {
            return added;
        }
    }

    return rocks::Result<void>::Success();
}

// 링 코스의 고리를 둔다(SkyCarrierMotion::AddRing의 순서).
rocks::Result<void> SpawnRings(rocks::World& world, const rocks::AssetManager& manager,
                               rocks::ObjectHandle motion) noexcept {
    const rocks::AssetId ahead = FindAsset(manager, RingAheadPath);
    const rocks::AssetId next = FindAsset(manager, RingNextPath);
    const rocks::AssetId passed = FindAsset(manager, RingPassedPath);
    for (rocks::uint32 index = 0; index < SkyCarrierCourseRings + 2; ++index) {
        const rocks::AssetId mesh = index < SkyCarrierCourseRings    ? ahead
                                    : index == SkyCarrierCourseRings ? next
                                                                     : passed;
        auto root = SpawnPart(world, mesh, Placed(ShipOrigin));
        if (!root) {
            return Fail(root.Error());
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion, [&root](SkyCarrierMotion& value) noexcept {
                return value.AddRing(root.Value());
            });
        if (!added) {
            return added;
        }
    }

    return rocks::Result<void>::Success();
}

// 항모(팬·갑판 기체를 붙인다)와 비행 기체, 이들을 움직이는 SkyCarrierMotion을 둔다. 돌려주는 값은
// 그 SkyCarrierMotion이다. 배와 나는 기체의 소리는 sound(SkyCarrierSound)에 더한다.
rocks::Result<rocks::ObjectHandle> SpawnShipAndAircraft(rocks::World& world,
                                                        const rocks::AssetManager& manager,
                                                        rocks::ObjectHandle sound) noexcept {
    using Made = rocks::Result<rocks::ObjectHandle>;
    auto ship = SpawnPart(world, FindAsset(manager, ShipPath), Placed(ShipOrigin));
    if (!ship) {
        return Made::Failure(ship.Error());
    }

    if (ship.Value().IsNull()) {
        return Made::Failure(rocks::ErrorCode::NotFound);
    }

    const rocks::AssetId upper = FindAsset(manager, UpperFanSpinPath);
    const rocks::AssetId lower = FindAsset(manager, LowerFanSpinPath);
    if (auto lifting = SpawnFans(world, upper, lower, SkyCarrierFans, ship.Value(), LiftFanRate);
        !lifting) {
        return Made::Failure(lifting.Error());
    }

    if (auto burning = SpawnFlames(world, FindAsset(manager, ShipFlamePath), SkyCarrierMainNozzles,
                                   ShipFlameScale, ship.Value());
        !burning) {
        return Made::Failure(burning.Error());
    }

    if (auto shimmering = SpawnFlames(world, FindAsset(manager, ShipHazePath),
                                      SkyCarrierMainNozzles, ShipHazeScale, ship.Value());
        !shimmering) {
        return Made::Failure(shimmering.Error());
    }

    if (auto sounding = AddShipSounds(world, sound, ship.Value()); !sounding) {
        return Made::Failure(sounding.Error());
    }

    const Fleet fleet{FindAsset(manager, FighterFlamePath),
                      FindAsset(manager, FighterHazePath),
                      FindAsset(manager, FighterPath),
                      FindAsset(manager, FighterFlightPath),
                      FindAsset(manager, ReconPath),
                      FindAsset(manager, ReconFlightPath),
                      FindAsset(manager, PropellerPath),
                      FindAsset(manager, StrikePath),
                      FindAsset(manager, RotorPath),
                      FindAsset(manager, LifterPath),
                      FindAsset(manager, LifterFlightPath),
                      FindAsset(manager, UpperFanPath),
                      FindAsset(manager, LowerFanPath),
                      upper,
                      lower};
    if (auto parked = SpawnParked(world, fleet, AircraftKind::Fighter, SkyCarrierParkedFighters,
                                  ship.Value());
        !parked) {
        return Made::Failure(parked.Error());
    }

    if (auto parked =
            SpawnParked(world, fleet, AircraftKind::Lifter, SkyCarrierParkedLifters, ship.Value());
        !parked) {
        return Made::Failure(parked.Error());
    }

    if (auto parked = SpawnParked(world, fleet, AircraftKind::Recon, SkyCarrierParkedReconDrones,
                                  ship.Value());
        !parked) {
        return Made::Failure(parked.Error());
    }

    if (auto parked = SpawnParked(world, fleet, AircraftKind::Strike, SkyCarrierParkedStrikeDrones,
                                  ship.Value());
        !parked) {
        return Made::Failure(parked.Error());
    }

    if (auto emblems = SpawnEmblems(world, manager, ship.Value()); !emblems) {
        return Made::Failure(emblems.Error());
    }

    auto motion = world.SpawnActorDeferred<SkyCarrierMotion>();
    if (!motion) {
        return Made::Failure(motion.Error());
    }

    if (auto set = world.With<SkyCarrierMotion>(
            motion.Value(),
            [&ship](SkyCarrierMotion& value) noexcept { value.SetShip(ship.Value(), ShipOrigin); });
        !set) {
        return Made::Failure(set.Error());
    }

    for (const FlyingAircraft& flying : FlyingAircrafts) {
        SkyCarrierPath path;
        path.center = ShipOrigin + Offset(flying.center);
        path.amplitude = Offset(flying.amplitude);
        path.periodSeconds = flying.periodSeconds;
        path.phase = flying.phase;
        path.followsPath = flying.followsPath;
        path.risesWithShip = flying.riseLead > 0.0;
        path.riseLead = flying.riseLead;
        const SkyCarrierPose start = SkyCarrierPoseAt(path, 0.0);
        rocks::Transform at = Placed(start.location);
        at.rotation = start.rotation;
        auto root = SpawnAircraft(world, fleet, flying.kind, at, rocks::ObjectHandle{}, true);
        if (!root) {
            return Made::Failure(root.Error());
        }

        if (root.Value().IsNull()) {
            continue;
        }

        rocks::Result<void> added = world.With<SkyCarrierMotion>(
            motion.Value(), [&root, &path](SkyCarrierMotion& value) noexcept {
                return value.AddAircraft(root.Value(), path);
            });
        if (added) {
            const float volume = flying.kind == AircraftKind::Fighter ? FighterVolume
                                 : flying.kind == AircraftKind::Recon ? ReconVolume
                                                                      : StrikeVolume;
            added = AddAircraftSound(world, sound, flying.kind, root.Value(), volume);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    for (rocks::uint32 wing = 0; wing < SkyCarrierFlybyWings; ++wing) {
        auto root = SpawnAircraft(world, fleet, AircraftKind::Fighter, Placed(ShipOrigin),
                                  rocks::ObjectHandle{}, true);
        if (!root) {
            return Made::Failure(root.Error());
        }

        if (root.Value().IsNull()) {
            break;
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion.Value(), [&root](SkyCarrierMotion& value) noexcept {
                return value.AddFlyby(root.Value());
            });
        if (added) {
            added =
                AddAircraftSound(world, sound, AircraftKind::Fighter, root.Value(), FlybyVolume);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    // 출격 장면의 기체다: 강습기와 앞서 나는 전투기들(SkyCarrierSortieAt의 번호 순서).
    for (rocks::uint32 index = 0; index < SkyCarrierSortieAircraft; ++index) {
        const AircraftKind kind = index == 0 ? AircraftKind::Lifter : AircraftKind::Fighter;
        auto root =
            SpawnAircraft(world, fleet, kind, Placed(ShipOrigin), rocks::ObjectHandle{}, true);
        if (!root) {
            return Made::Failure(root.Error());
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion.Value(), [&root](SkyCarrierMotion& value) noexcept {
                return value.AddSortie(root.Value());
            });
        if (added && !root.Value().IsNull()) {
            added = AddAircraftSound(world, sound, kind, root.Value(),
                                     index == 0 ? LifterVolume : FlybyVolume, index == 0);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    if (auto armed = SpawnTurrets(world, manager, ship.Value(), motion.Value()); !armed) {
        return Made::Failure(armed.Error());
    }

    if (auto course = SpawnRings(world, manager, motion.Value()); !course) {
        return Made::Failure(course.Error());
    }

    if (auto finished = world.FinishSpawning(motion.Value()); !finished) {
        return Made::Failure(finished.Error());
    }

    return Made::Success(motion.Value());
}

rocks::Result<void> SpawnClouds(rocks::World& world, const rocks::AssetManager& manager) noexcept {
    const rocks::AssetId material = FindAsset(manager, CloudPath);
    if (material.IsNull()) {
        return rocks::Result<void>::Success();
    }

    auto clouds = world.SpawnActorDeferred<rocks::VolumetricCloud>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!clouds) {
        return Fail(clouds.Error());
    }

    auto root = RootOf(world, clouds.Value());
    if (!root) {
        return Fail(root.Error());
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::Object> reference(allocator);
    reference.asset = material;
    rocks::Result<void> set = world.With<rocks::VolumetricCloudComponent>(
        root.Value(), [&reference](rocks::VolumetricCloudComponent& component) noexcept {
            rocks::Result<void> result = component.SetLayerBottomAltitude(CloudBottomKilometers);
            if (result) {
                result = component.SetLayerHeight(CloudHeightKilometers);
            }

            if (result) {
                result = component.SetTracingMaxDistance(CloudTracingKilometers);
            }

            if (result) {
                result = component.SetViewSampleCountScale(CloudViewSampleScale);
            }

            if (result) {
                result = component.SetShadowViewSampleCountScale(CloudShadowSampleScale);
            }

            if (result) {
                result = component.SetShadowTracingDistance(CloudShadowTracingKilometers);
            }

            if (result) {
                result = component.SetWindVelocity(rocks::Vec3d(-CloudWindSpeed, 0.0, 0.0));
            }

            if (result) {
                result = component.SetMaterial(reference);
            }

            return result;
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(clouds.Value());
}

// 대기, 해, 하늘빛, 화면 효과다.
rocks::Result<void> SpawnLighting(rocks::World& world) noexcept {
    if (auto sky = world.SpawnActor<rocks::SkyAtmosphere>(
            rocks::SpawnParams::At(rocks::Transform::Identity()));
        !sky) {
        return Fail(sky.Error());
    }

    auto sun = world.SpawnActorDeferred<rocks::DirectionalLight>(
        rocks::SpawnParams::At(Placed(ShipOrigin)));
    if (!sun) {
        return Fail(sun.Error());
    }

    auto sunRoot = RootOf(world, sun.Value());
    if (!sunRoot) {
        return Fail(sunRoot.Error());
    }

    const rocks::Quatd sunRotation =
        rocks::Rotator<double>(SunPitchDegrees, SunYawDegrees, 0.0).ToQuaternion();
    rocks::Result<void> lit = world.With<rocks::DirectionalLightComponent>(
        sunRoot.Value(), [&sunRotation](rocks::DirectionalLightComponent& light) noexcept {
            light.SetMobility(rocks::ComponentMobility::Movable);
            rocks::Result<void> result = light.SetRelativeRotation(sunRotation);
            if (result) {
                result = light.SetIntensity(SunIntensityLux);
            }

            if (result) {
                result = light.SetDynamicShadowDistanceMovableLight(SunShadowDistance);
            }

            if (result) {
                result = light.SetDynamicShadowCascades(SunShadowCascades);
            }

            if (result) {
                result = light.SetAtmosphereSunDiskColorScale(
                    rocks::LinearColor(SunDiskScale, SunDiskScale, SunDiskScale));
            }

            // 배가 해를 가릴 때 가장자리로 햇살 줄기가 샌다.
            if (result) {
                result = light.SetEnableLightShaftBloom(true);
            }

            if (result) {
                result = light.SetBloomScale(SunShaftScale);
            }

            return result;
        });
    if (!lit) {
        return lit;
    }

    if (auto finished = world.FinishSpawning(sun.Value()); !finished) {
        return finished;
    }

    // sky light는 항모 자리에서 하늘과 구름을 찍는다. 아래쪽 반구도 살려 구름에서 올라오는 빛이 배
    // 밑면을 채운다.
    auto skyLight =
        world.SpawnActorDeferred<rocks::SkyLight>(rocks::SpawnParams::At(Placed(ShipOrigin)));
    if (!skyLight) {
        return Fail(skyLight.Error());
    }

    auto skyRoot = RootOf(world, skyLight.Value());
    if (!skyRoot) {
        return Fail(skyRoot.Error());
    }

    rocks::Result<void> captured = world.With<rocks::SkyLightComponent>(
        skyRoot.Value(), [](rocks::SkyLightComponent& light) noexcept {
            if (auto real = light.SetRealTimeCapture(true); !real) {
                return real;
            }

            return light.SetLowerHemisphereIsBlack(false);
        });
    if (!captured) {
        return captured;
    }

    if (auto finished = world.FinishSpawning(skyLight.Value()); !finished) {
        return finished;
    }

    auto effects = world.SpawnActor<rocks::Actor>();
    if (!effects) {
        return Fail(effects.Error());
    }

    auto post = world.AddComponent<rocks::PostProcessComponent>(effects.Value());
    if (!post) {
        return Fail(post.Error());
    }

    rocks::PostProcessSettings settings;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = 0.6f;
    // 노출 범위(EV100)를 좁힌다. 흰 구름이 화면을 채우면 자동 노출이 구름을 회색으로, 배를 검게
    // 만든다.
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = 1.5f;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = 2.1f;
    settings.overrideAmbientOcclusionIntensity = true;
    settings.ambientOcclusionIntensity = 0.7f;
    settings.overrideAmbientOcclusionRadius = true;
    settings.ambientOcclusionRadius = 300.0f;
    // 해가 화면에 들어올 때만 렌즈 플레어가 생기게 한다. 문턱은 햇빛 받은 구름보다 높다.
    settings.overrideLensFlareIntensity = true;
    settings.lensFlareIntensity = LensFlareIntensity;
    settings.overrideLensFlareBokehSize = true;
    settings.lensFlareBokehSize = LensFlareBokehSize;
    settings.overrideLensFlareThreshold = true;
    settings.lensFlareThreshold = LensFlareThreshold;
    return world.With<rocks::PostProcessComponent>(
        post.Value(), [&settings](rocks::PostProcessComponent& component) noexcept {
            component.SetUnbound(true);
            return component.SetSettings(settings);
        });
}

rocks::Result<rocks::Transform> CameraStart(const char* focus) noexcept {
    const rocks::StringView wanted(focus == nullptr ? "wide" : focus);
    for (const FocusView& view : FocusViews) {
        if (view.name == wanted) {
            const rocks::Vec3d eye = Offset(view.eye);
            return rocks::Result<rocks::Transform>::Success(
                Placed(ShipOrigin + eye,
                       rocks::Rotator<double>::FromDirection(Offset(view.target) - eye)));
        }
    }

    rocks::Log::Error(LogSkyCarrier,
                      "--showcase-focus {Name} is not a sky carrier view; use wide, front, side, "
                      "stern, belly, fan, deck, lifter or sun",
                      wanted);
    return rocks::Result<rocks::Transform>::Failure(rocks::ErrorCode::NotFound);
}

} // namespace

rocks::Result<void> PopulateSkyCarrier(rocks::World& world, bool tour, double tourStart,
                                       const char* focus) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    const rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogSkyCarrier, "The sky carrier demo needs the engine asset manager "
                                         "(cooked content); the world has none");
        return Fail(rocks::ErrorCode::NotFound);
    }

    auto start = CameraStart(focus);
    if (!start) {
        return Fail(start.Error());
    }

    if (auto spawned = world.SpawnActor<rocks::PlayerStart>(rocks::SpawnParams::At(start.Value()));
        !spawned) {
        return Fail(spawned.Error());
    }

    if (auto lighting = SpawnLighting(world); !lighting) {
        return lighting;
    }

    if (auto clouds = SpawnClouds(world, *manager); !clouds) {
        return clouds;
    }

    auto sound = world.SpawnActorDeferred<SkyCarrierSound>();
    if (!sound) {
        return Fail(sound.Error());
    }

    auto ship = SpawnShipAndAircraft(world, *manager, sound.Value());
    if (!ship) {
        return Fail(ship.Error());
    }

    auto camera = world.SpawnActorDeferred<SkyCarrierTourCamera>();
    if (!camera) {
        return Fail(camera.Error());
    }

    if (auto set = world.With<SkyCarrierTourCamera>(
            camera.Value(),
            [tour, tourStart, &ship](SkyCarrierTourCamera& value) noexcept {
                value.SetOrigin(ShipOrigin);
                value.SetMotion(ship.Value());
                value.SetStartActive(tour, tourStart);
            });
        !set) {
        return Fail(set.Error());
    }

    if (auto finished = world.FinishSpawning(camera.Value()); !finished) {
        return finished;
    }

    // 투어가 먼저 시각을 정하고 항모가 그 프레임에 따라간다: 장면이 바뀌는 프레임에 배가 지난
    // 장면의 높이로 보이지 않는다.
    if (auto ordered = world.AddTickPrerequisite({ship.Value()}, {camera.Value()}); !ordered) {
        return ordered;
    }

    if (auto set = world.With<SkyCarrierSound>(sound.Value(),
                                               [&camera](SkyCarrierSound& value) noexcept {
                                                   value.SetTour(ShipOrigin, camera.Value());
                                               });
        !set) {
        return Fail(set.Error());
    }

    if (auto finished = world.FinishSpawning(sound.Value()); !finished) {
        return finished;
    }

    auto music = world.SpawnActorDeferred<SkyCarrierMusic>();
    if (!music) {
        return Fail(music.Error());
    }

    const rocks::AssetId theme = FindAsset(*manager, MusicPath);
    if (auto set = world.With<SkyCarrierMusic>(music.Value(),
                                               [&camera, &theme](SkyCarrierMusic& value) noexcept {
                                                   value.Setup(camera.Value(), theme);
                                               });
        !set) {
        return Fail(set.Error());
    }

    if (auto finished = world.FinishSpawning(music.Value()); !finished) {
        return finished;
    }

    auto hud = world.SpawnActorDeferred<SkyCarrierHud>();
    if (!hud) {
        return Fail(hud.Error());
    }

    const rocks::AssetId letters = FindAsset(*manager, HudLettersPath);
    if (auto set = world.With<SkyCarrierHud>(hud.Value(),
                                             [&camera, &letters](SkyCarrierHud& value) noexcept {
                                                 value.Setup(camera.Value(), letters);
                                             });
        !set) {
        return Fail(set.Error());
    }

    if (auto finished = world.FinishSpawning(hud.Value()); !finished) {
        return finished;
    }

    rocks::Log::Info(LogSkyCarrier,
                     "Sky carrier demo: {Fans} lift ducts, {Flying} aircraft in flight, tour of "
                     "{Seconds} s, {State} (T toggles)",
                     sizeof(SkyCarrierFans) / sizeof(SkyCarrierFans[0]),
                     sizeof(FlyingAircrafts) / sizeof(FlyingAircrafts[0]),
                     SkyCarrierTourLapSeconds(), tour ? "on" : "off");
    return rocks::Result<void>::Success();
}

} // namespace sandbox
