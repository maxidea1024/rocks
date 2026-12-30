#include "SkyCarrierShowcase.h"
#include "SkyCarrierCourse.h"
#include "SkyCarrierCrew.h"
#include "SkyCarrierFlyby.h"
#include "SkyCarrierHud.h"
#include "SkyCarrierLayout.h"
#include "SkyCarrierMotion.h"
#include "SkyCarrierRadio.h"
#include "SkyCarrierRig.h"
#include "SkyCarrierSound.h"
#include "SkyCarrierSpawn.h"
#include "SkyCarrierTour.h"
#include "SkyCarrierTrack.h"
#include "SkyCarrierTunnelScene.h"
#include "SandboxSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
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
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox {

namespace {

using namespace sky_carrier;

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

// 강습기 조종석의 실내등이다: 두 자리 사이 천장에서 계기판과 카본 벽을 비춘다. 동체 안에 있어
// 바깥 면은 빛을 등진다(그림자가 없어도 새지 않는다).
constexpr rocks::Vec3d CockpitLampAt(475.0, 0.0, 345.0);
constexpr Lamp CockpitLamp{{0.80f, 0.91f, 1.0f, 1.0f}, 2.5f, 230.0f, 12.0f};
constexpr double DroneRotorRate = 700.0;
constexpr double PropellerRate = 1100.0;
// 1 m짜리 화염 메시를 늘리는 배율(길이, 너비, 높이 — m)이다.
constexpr rocks::Vec3d ShipFlameScale(30.0, 5.0, 4.2);
constexpr rocks::Vec3d FighterFlameScale(4.2, 1.0, 0.46);
// 노즐 꽃잎 안쪽(반지름 47 cm)에 꼭 맞는 너비다.
constexpr rocks::Vec3d LifterFlameScale(3.9, 0.88, 0.88);
// 노즐에서 퍼져 나가며 뒤쪽 화면을 일그러뜨리는 아지랑이의 배율이다. 화염보다 훨씬 길다.
constexpr rocks::Vec3d ShipHazeScale(80.0, 6.0, 5.2);
constexpr rocks::Vec3d FighterHazeScale(17.0, 1.35, 0.95);
constexpr rocks::Vec3d LifterHazeScale(16.0, 1.5, 1.5);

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
// 움직이는 부품을 뗀 강습기 동체다.
constexpr const char* LifterBodyPath = "/Game/SkyCarrier/Meshes/SM_AssaultLifter_Body";
// 기체의 유리다. Polyte가 불투명한 동체를 그리도록 따로 떼어 둔 메시이고, 주기한 기체와 나는
// 기체가 함께 쓴다.
constexpr const char* FighterGlassPath = "/Game/SkyCarrier/Meshes/SM_CarrierFighter_Glass";
constexpr const char* LifterGlassPath = "/Game/SkyCarrier/Meshes/SM_AssaultLifter_Glass";
constexpr rocks::StringView MeshFolder = "/Game/SkyCarrier/Meshes/";
// 갑판에서 뒷문을 여닫는 강습기다(SkyCarrierParkedLifters의 번호 — 뒷문이 카메라를 보게 세웠다).
constexpr rocks::usize RampLifter = 3;
constexpr const char* PropellerPath = "/Game/SkyCarrier/Meshes/SM_ReconDrone_Propeller";
constexpr const char* StrikePath = "/Game/SkyCarrier/Meshes/SM_StrikeDrone";
constexpr const char* RotorPath = "/Game/SkyCarrier/Meshes/SM_StrikeDrone_Rotor";
constexpr const char* ShipFlamePath = "/Game/SkyCarrier/Meshes/SM_JetFlame_Ship";
constexpr const char* FighterFlamePath = "/Game/SkyCarrier/Meshes/SM_JetFlame_Fighter";
constexpr const char* LifterFlamePath = "/Game/SkyCarrier/Meshes/SM_JetFlame_Lifter";
constexpr const char* ShipHazePath = "/Game/SkyCarrier/Meshes/SM_JetHaze_Ship";
constexpr const char* FighterHazePath = "/Game/SkyCarrier/Meshes/SM_JetHaze_Fighter";
constexpr const char* TurretPath = "/Game/SkyCarrier/Meshes/SM_CarrierTurret";
constexpr const char* TurretGunsPath = "/Game/SkyCarrier/Meshes/SM_CarrierTurret_Guns";
constexpr const char* RingAheadPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Ahead";
constexpr const char* RingNextPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Next";
constexpr const char* RingPassedPath = "/Game/SkyCarrier/Meshes/SM_CourseRing_Passed";
constexpr const char* ShockWavePath = "/Game/SkyCarrier/Meshes/SM_ShockWave_Boost";
constexpr const char* VaporConePath = "/Game/SkyCarrier/Meshes/SM_VaporCone_Boost";
// 투어에 맞춰 트는 긴 소리다.
struct TrackPlacement {
    const char* path;
    SkyCarrierTrackKind kind;
};

constexpr TrackPlacement Tracks[] = {
    {"/Game/SkyCarrier/Sounds/S_CarrierTheme", SkyCarrierTrackKind::Music},
    {"/Game/SkyCarrier/Sounds/S_CarrierRadio", SkyCarrierTrackKind::Radio},
};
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
    rocks::AssetId fighterFlame;
    rocks::AssetId lifterFlame;
    rocks::AssetId haze;
    rocks::AssetId fighter;
    rocks::AssetId fighterFlight;
    rocks::AssetId recon;
    rocks::AssetId reconFlight;
    rocks::AssetId propeller;
    rocks::AssetId strike;
    rocks::AssetId rotor;
    rocks::AssetId lifter;
    rocks::AssetId lifterBody;
    rocks::AssetId fighterGlass;
    rocks::AssetId lifterGlass;
    rocks::AssetId upperFan;
    rocks::AssetId lowerFan;
    rocks::AssetId upperFanSpin;
    rocks::AssetId lowerFanSpin;
    // 움직이는 부품이다(SkyCarrierLayout.h의 표와 같은 순서).
    rocks::AssetId fighterJoints[SkyCarrierRig::MaxJoints];
    rocks::AssetId lifterJoints[SkyCarrierRig::MaxJoints];
    rocks::AssetId sleeves[SkyCarrierRig::MaxRams];
    rocks::AssetId rods[SkyCarrierRig::MaxRams];
};

// 기체를 두는 상태다.
enum class AircraftState : rocks::uint8 {
    // 한 덩어리로 갑판에 서 있다.
    Parked,
    // 바퀴를 내린 한 덩어리에 화염이 난다(사출 레일의 전투기).
    Fired,
    // 갑판에 서 있지만 부품이 움직인다(강습기).
    Posable,
    // 난다: 부품이 움직이고 로터가 돌고 화염이 난다.
    Flying
};

// 부품 메시(이름만)를 찾는다. 이름이 없으면(null) null id다.
rocks::AssetId FindPart(const rocks::AssetManager& manager, rocks::StringView name) noexcept {
    if (name.IsEmpty()) {
        return rocks::AssetId{};
    }

    char storage[128];
    rocks::FixedStringBuilder path{rocks::Span<char>(storage)};
    // 생성 헤더의 이름은 이보다 훨씬 짧다. 잘리면 아래에서 찾지 못해 Error 로그가 남는다.
    (void)path.TryAppendFormat("{}{}", MeshFolder, name);
    return FindAsset(manager, path.View());
}

// 표의 부품을 부모에 붙여 두고 rig를 채운다. 자리와 회전은 SkyCarrierRig::Apply가 정한다.
rocks::Result<void> SpawnJoints(rocks::World& world, rocks::Span<const SkyCarrierJoint> table,
                                const rocks::AssetId (&meshes)[SkyCarrierRig::MaxJoints],
                                SkyCarrierRig& rig) noexcept {
    for (rocks::usize index = 0; index < table.Size(); ++index) {
        const SkyCarrierJoint& joint = table[index];
        const rocks::ObjectHandle parent = joint.parent < 0 ? rig.root : rig.joints[joint.parent];
        auto part = SpawnPart(world, meshes[index],
                              Placed(rocks::Vec3d(joint.pivot.x, joint.pivot.y, joint.pivot.z)),
                              parent.IsNull() ? rig.root : parent);
        if (!part) {
            return Fail(part.Error());
        }

        rig.joints[index] = part.Value();
    }

    return rocks::Result<void>::Success();
}

// 강습기의 유압 실린더다: 두 토막 모두 동체에 붙고 서로를 겨눈다.
rocks::Result<void> SpawnRams(rocks::World& world, const Fleet& fleet,
                              SkyCarrierRig& rig) noexcept {
    for (rocks::usize index = 0;
         index < sizeof(SkyCarrierLifterRams) / sizeof(SkyCarrierLifterRams[0]); ++index) {
        const SkyCarrierOffset& anchor = SkyCarrierLifterRams[index].anchor;
        const rocks::Transform at = Placed(rocks::Vec3d(anchor.x, anchor.y, anchor.z));
        auto sleeve = SpawnPart(world, fleet.sleeves[index], at, rig.root);
        auto rod = SpawnPart(world, fleet.rods[index], at, rig.root);
        if (!sleeve || !rod) {
            return Fail(!sleeve ? sleeve.Error() : rod.Error());
        }

        rig.sleeves[index] = sleeve.Value();
        rig.rods[index] = rod.Value();
    }

    return rocks::Result<void>::Success();
}

// 노즐마다 화염이나 아지랑이 메시를 둔다. 그림자는 만들지 않는 반투명 재질이다. rig가 있으면
// 추력에 따라 길이를 바꾸도록 거기에 더한다.
template <rocks::usize Count>
rocks::Result<void> SpawnFlames(rocks::World& world, rocks::AssetId mesh,
                                const SkyCarrierOffset (&nozzles)[Count], const rocks::Vec3d& scale,
                                rocks::ObjectHandle parent, SkyCarrierRig* rig = nullptr) noexcept {
    for (const SkyCarrierOffset& nozzle : nozzles) {
        rocks::Transform at = Placed(rocks::Vec3d(nozzle.x, nozzle.y, nozzle.z));
        at.scale = scale;
        auto flame = SpawnPart(world, mesh, at, parent);
        if (!flame) {
            return Fail(flame.Error());
        }

        if (rig != nullptr && rig->exhaustCount < SkyCarrierRig::MaxExhausts &&
            !flame.Value().IsNull()) {
            rig->exhausts[rig->exhaustCount] = flame.Value();
            rig->exhaustScales[rig->exhaustCount] = scale;
            ++rig->exhaustCount;
        }
    }

    return rocks::Result<void>::Success();
}

// 간접광과 거리장에서 뺀다. 메시가 없어 만들지 않은 부품(빈 handle)은 건너뛴다.
rocks::Result<void> LetLightThrough(rocks::World& world, rocks::ObjectHandle part) noexcept {
    if (part.IsNull()) {
        return rocks::Result<void>::Success();
    }

    return world.With<rocks::PrimitiveComponent>(
        part, [](rocks::PrimitiveComponent& primitive) noexcept {
            primitive.SetAffectDistanceFieldLighting(false);
            primitive.SetAffectDynamicIndirectLighting(false);
        });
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

        // 도는 팬의 메시는 눈에 보이는 잔상을 그린 막힌 원판이다. 실제로는 날개 사이로 빛이
        // 지나가므로 간접광을 막는 물체로 세지 않는다.
        if (turnRate != 0.0) {
            auto open = LetLightThrough(world, top.Value());
            if (open) {
                open = LetLightThrough(world, bottom.Value());
            }

            if (!open) {
                return open;
            }
        }
    }

    return rocks::Result<void>::Success();
}

// 노즐마다 화염과 아지랑이를 둔다.
template <rocks::usize Count>
rocks::Result<void> SpawnExhaust(rocks::World& world, rocks::AssetId flame, rocks::AssetId haze,
                                 const SkyCarrierOffset (&nozzles)[Count],
                                 const rocks::Vec3d& flameScale, const rocks::Vec3d& hazeScale,
                                 SkyCarrierRig& rig) noexcept {
    if (auto burning = SpawnFlames(world, flame, nozzles, flameScale, rig.root, &rig); !burning) {
        return burning;
    }

    return SpawnFlames(world, haze, nozzles, hazeScale, rig.root, &rig);
}

// 기체 하나와 그 부품·프로펠러·로터·리프트 팬을 둔다. 메시가 없으면 root가 빈 rig다.
rocks::Result<SkyCarrierRig> SpawnAircraft(rocks::World& world, const Fleet& fleet,
                                           AircraftKind kind, const rocks::Transform& at,
                                           rocks::ObjectHandle parent,
                                           AircraftState state) noexcept {
    using Made = rocks::Result<SkyCarrierRig>;
    const bool flying = state == AircraftState::Flying;
    const bool fired = state == AircraftState::Fired;
    const rocks::AssetId body =
        kind == AircraftKind::Fighter    ? (flying ? fleet.fighterFlight : fleet.fighter)
        : kind == AircraftKind::Recon    ? (flying ? fleet.reconFlight : fleet.recon)
        : kind == AircraftKind::Strike   ? fleet.strike
        : state == AircraftState::Parked ? fleet.lifter
                                         : fleet.lifterBody;
    auto root = SpawnPart(world, body, at, parent);
    if (!root) {
        return Made::Failure(root.Error());
    }

    SkyCarrierRig rig;
    rig.root = root.Value();
    if (rig.root.IsNull()) {
        return Made::Success(rig);
    }

    const rocks::AssetId panes = kind == AircraftKind::Fighter  ? fleet.fighterGlass
                                 : kind == AircraftKind::Lifter ? fleet.lifterGlass
                                                                : rocks::AssetId{};
    auto glass = SpawnPart(world, panes, Placed(rocks::Vec3d(0.0, 0.0, 0.0)), rig.root);
    if (!glass) {
        return Made::Failure(glass.Error());
    }

    rig.glass = glass.Value();
    rocks::Result<void> fitted = rocks::Result<void>::Success();
    if (kind == AircraftKind::Fighter && flying) {
        rig.airframe = SkyCarrierAirframe::Fighter;
        fitted = SpawnJoints(world, SkyCarrierFighterJoints, fleet.fighterJoints, rig);
        if (fitted) {
            fitted = SpawnExhaust(world, fleet.fighterFlame, fleet.haze, SkyCarrierFighterNozzles,
                                  FighterFlameScale, FighterHazeScale, rig);
        }
    } else if (kind == AircraftKind::Fighter && fired) {
        fitted = SpawnExhaust(world, fleet.fighterFlame, fleet.haze, SkyCarrierFighterNozzles,
                              FighterFlameScale, FighterHazeScale, rig);
    } else if (kind == AircraftKind::Lifter) {
        fitted = SpawnFans(world, flying ? fleet.upperFanSpin : fleet.upperFan,
                           flying ? fleet.lowerFanSpin : fleet.lowerFan, SkyCarrierLifterFans,
                           rig.root, flying ? LifterFanRate : 0.0);
        if (fitted && state != AircraftState::Parked) {
            rig.airframe = SkyCarrierAirframe::Lifter;
            fitted = SpawnJoints(world, SkyCarrierLifterJoints, fleet.lifterJoints, rig);
            if (fitted) {
                fitted = SpawnRams(world, fleet, rig);
            }
        }

        if (fitted && flying) {
            fitted = SpawnExhaust(world, fleet.lifterFlame, fleet.haze, SkyCarrierLifterNozzles,
                                  LifterFlameScale, LifterHazeScale, rig);
        }
    } else if (kind == AircraftKind::Recon) {
        const SkyCarrierOffset& shaft = SkyCarrierReconPropeller;
        auto propeller =
            SpawnPart(world, fleet.propeller, Placed(rocks::Vec3d(shaft.x, shaft.y, shaft.z)),
                      rig.root, rocks::Rotator<double>(0.0, 0.0, flying ? PropellerRate : 0.0));
        if (!propeller) {
            fitted = Fail(propeller.Error());
        }
    } else if (kind == AircraftKind::Strike) {
        // 네 로터는 이웃끼리 반대로 돈다.
        double turn = 1.0;
        for (const SkyCarrierOffset& hub : SkyCarrierStrikeRotors) {
            auto rotor =
                SpawnPart(world, fleet.rotor, Placed(rocks::Vec3d(hub.x, hub.y, hub.z)), rig.root,
                          rocks::Rotator<double>(0.0, flying ? DroneRotorRate * turn : 0.0, 0.0));
            if (!rotor) {
                return Made::Failure(rotor.Error());
            }

            turn = hub.y > 0.0f ? turn : -turn;
        }
    }

    return fitted ? Made::Success(rig) : Made::Failure(fitted.Error());
}

constexpr rocks::usize ParkedFighterCount =
    sizeof(SkyCarrierParkedFighters) / sizeof(SkyCarrierParkedFighters[0]);

// 갑판에 세운다. posable번 기체는 부품이 움직이고 motion이 다룬다. empty번 자리는 비운다.
template <rocks::usize Count>
rocks::Result<void> SpawnParked(rocks::World& world, const Fleet& fleet, AircraftKind kind,
                                const SkyCarrierSpot (&spots)[Count], rocks::ObjectHandle ship,
                                rocks::ObjectHandle motion = {}, rocks::usize posable = Count,
                                rocks::usize empty = Count) noexcept {
    static_assert(Count > 0);
    for (rocks::usize index = 0; index < Count; ++index) {
        if (index == empty) {
            continue;
        }

        const SkyCarrierSpot& spot = spots[index];
        auto parked =
            SpawnAircraft(world, fleet, kind,
                          Placed(rocks::Vec3d(spot.x, spot.y, spot.z),
                                 rocks::Rotator<double>(spot.pitch, spot.yaw, 0.0)),
                          ship, index == posable ? AircraftState::Posable : AircraftState::Parked);
        if (!parked) {
            return Fail(parked.Error());
        }

        if (index != posable || parked.Value().root.IsNull()) {
            continue;
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion, [&parked](SkyCarrierMotion& value) noexcept {
                return value.AddParked(parked.Value());
            });
        if (!added) {
            return added;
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

// 나는 기체 하나의 소리다. ownAircraft는 투어에서 조종석이 실리는 강습기, leaps는 링 코스의 끝에서
// 도약하는 전투기다.
rocks::Result<void> AddAircraftSound(rocks::World& world, rocks::ObjectHandle sound,
                                     AircraftKind kind, rocks::ObjectHandle root, float volume,
                                     bool ownAircraft = false, bool leaps = false) noexcept {
    SkyCarrierSoundSource source;
    source.root = root;
    source.volume = volume;
    source.ownAircraft = ownAircraft;
    source.leaps = leaps;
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
    for (rocks::uint32 index = 0; index < SkyCarrierRingSlots; ++index) {
        const rocks::AssetId mesh = index < SkyCarrierCourseRings     ? ahead
                                    : index + 2 < SkyCarrierRingSlots ? next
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

// 도약의 파동 고리와 수증기 원뿔을 둔다. 메시가 없으면 그것만 뺀다.
rocks::Result<void> SpawnBoost(rocks::World& world, const rocks::AssetManager& manager,
                               rocks::ObjectHandle motion) noexcept {
    const rocks::AssetId wave = FindAsset(manager, ShockWavePath);
    const rocks::AssetId vapor = FindAsset(manager, VaporConePath);
    for (rocks::usize index = 0; index <= SkyCarrierBoost::Waves; ++index) {
        const bool last = index == SkyCarrierBoost::Waves;
        auto mesh = SpawnPart(world, last ? vapor : wave, Placed(ShipOrigin));
        if (!mesh) {
            return Fail(mesh.Error());
        }

        if (mesh.Value().IsNull()) {
            continue;
        }

        auto added =
            world.With<SkyCarrierMotion>(motion, [&mesh, last](SkyCarrierMotion& value) noexcept {
                return last ? value.SetBoostVapor(mesh.Value()) : value.AddBoostWave(mesh.Value());
            });
        if (!added) {
            return added;
        }
    }

    return rocks::Result<void>::Success();
}

// 우현 사출 레일의 전투기다. 바퀴를 내린 기체와 접은 기체를 같은 자리에 두고 SkyCarrierMotion이
// 하나만 보인다.
rocks::Result<void> SpawnCatapult(rocks::World& world, const Fleet& fleet,
                                  rocks::ObjectHandle sound, rocks::ObjectHandle motion) noexcept {
    auto wheels = SpawnAircraft(world, fleet, AircraftKind::Fighter, Placed(ShipOrigin),
                                rocks::ObjectHandle{}, AircraftState::Fired);
    auto clean = SpawnAircraft(world, fleet, AircraftKind::Fighter, Placed(ShipOrigin),
                               rocks::ObjectHandle{}, AircraftState::Flying);
    if (!wheels || !clean) {
        return Fail(!wheels ? wheels.Error() : clean.Error());
    }

    rocks::Result<void> added =
        world.With<SkyCarrierMotion>(motion, [&wheels, &clean](SkyCarrierMotion& value) noexcept {
            return value.AddCatapult(wheels.Value(), clean.Value());
        });
    // 소리는 보이는 기체에서만 난다.
    for (const rocks::ObjectHandle& root : {wheels.Value().root, clean.Value().root}) {
        if (added && !root.IsNull()) {
            added = AddAircraftSound(world, sound, AircraftKind::Fighter, root, FighterVolume);
        }
    }

    return added;
}

// 항모의 선체다. 거리장과 카드가 조각마다 생기도록 격자로 자른 메시(split_ship.py)들을 첫 조각에
// 같은 원점으로 붙인다. 리프트 팬 위의 보호 격자는 살이 거리장의 칸보다 가늘어 막힌 뚜껑이
// 되므로 따로 두고 간접광은 지나가게 한다. 돌려주는 값은 첫 조각이다. 하나라도 없으면 구멍 난
// 배 대신 실패한다.
rocks::Result<rocks::ObjectHandle> SpawnHull(rocks::World& world,
                                             const rocks::AssetManager& manager) noexcept {
    using Made = rocks::Result<rocks::ObjectHandle>;
    rocks::ObjectHandle root;
    for (int index = 0; index < SkyCarrierShipParts; ++index) {
        char storage[32];
        rocks::FixedStringBuilder name{rocks::Span<char>(storage)};
        if (auto named = name.TryAppendFormat("SM_SkyCarrier_Part{}{}", index / 10, index % 10);
            !named) {
            return Made::Failure(named.Error());
        }

        const rocks::AssetId mesh = FindPart(manager, name.View());
        auto part = root.IsNull() ? SpawnPart(world, mesh, Placed(ShipOrigin))
                                  : SpawnPart(world, mesh, rocks::Transform(), root);
        if (!part) {
            return part;
        }

        if (part.Value().IsNull()) {
            return Made::Failure(rocks::ErrorCode::NotFound);
        }

        root = root.IsNull() ? part.Value() : root;
    }

    auto grilles =
        SpawnPart(world, FindPart(manager, "SM_SkyCarrier_Grilles"), rocks::Transform(), root);
    if (!grilles) {
        return grilles;
    }

    if (grilles.Value().IsNull()) {
        return Made::Failure(rocks::ErrorCode::NotFound);
    }

    if (auto open = LetLightThrough(world, grilles.Value()); !open) {
        return Made::Failure(open.Error());
    }

    return Made::Success(root);
}

// 항모(팬·갑판 기체를 붙인다)와 비행 기체, 이들을 움직이는 SkyCarrierMotion을 둔다. 돌려주는 값은
// 그 SkyCarrierMotion이다. 배와 나는 기체의 소리는 sound(SkyCarrierSound)에 더한다.
rocks::Result<rocks::ObjectHandle> SpawnShipAndAircraft(rocks::World& world,
                                                        const rocks::AssetManager& manager,
                                                        rocks::ObjectHandle sound) noexcept {
    using Made = rocks::Result<rocks::ObjectHandle>;
    auto ship = SpawnHull(world, manager);
    if (!ship) {
        return ship;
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

    Fleet fleet{FindAsset(manager, FighterFlamePath),
                FindAsset(manager, LifterFlamePath),
                FindAsset(manager, FighterHazePath),
                FindAsset(manager, FighterPath),
                FindAsset(manager, FighterFlightPath),
                FindAsset(manager, ReconPath),
                FindAsset(manager, ReconFlightPath),
                FindAsset(manager, PropellerPath),
                FindAsset(manager, StrikePath),
                FindAsset(manager, RotorPath),
                FindAsset(manager, LifterPath),
                FindAsset(manager, LifterBodyPath),
                FindAsset(manager, FighterGlassPath),
                FindAsset(manager, LifterGlassPath),
                FindAsset(manager, UpperFanPath),
                FindAsset(manager, LowerFanPath),
                upper,
                lower,
                {},
                {},
                {},
                {}};
    for (rocks::usize index = 0;
         index < sizeof(SkyCarrierFighterJoints) / sizeof(SkyCarrierFighterJoints[0]); ++index) {
        fleet.fighterJoints[index] = FindPart(manager, SkyCarrierFighterJoints[index].mesh);
    }

    for (rocks::usize index = 0;
         index < sizeof(SkyCarrierLifterJoints) / sizeof(SkyCarrierLifterJoints[0]); ++index) {
        fleet.lifterJoints[index] = FindPart(manager, SkyCarrierLifterJoints[index].mesh);
    }

    for (rocks::usize index = 0;
         index < sizeof(SkyCarrierLifterRams) / sizeof(SkyCarrierLifterRams[0]); ++index) {
        fleet.sleeves[index] = FindPart(manager, SkyCarrierLifterRams[index].sleeve);
        fleet.rods[index] = FindPart(manager, SkyCarrierLifterRams[index].rod);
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

    if (auto parked = SpawnParked(world, fleet, AircraftKind::Fighter, SkyCarrierParkedFighters,
                                  ship.Value(), {}, ParkedFighterCount, SkyCarrierCatapultFighter);
        !parked) {
        return Made::Failure(parked.Error());
    }

    if (auto parked = SpawnParked(world, fleet, AircraftKind::Lifter, SkyCarrierParkedLifters,
                                  ship.Value(), motion.Value(), RampLifter);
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
        auto rig = SpawnAircraft(world, fleet, flying.kind, at, rocks::ObjectHandle{},
                                 AircraftState::Flying);
        if (!rig) {
            return Made::Failure(rig.Error());
        }

        if (rig.Value().root.IsNull()) {
            continue;
        }

        rocks::Result<void> added = world.With<SkyCarrierMotion>(
            motion.Value(), [&rig, &path](SkyCarrierMotion& value) noexcept {
                return value.AddAircraft(rig.Value(), path);
            });
        if (added) {
            const float volume = flying.kind == AircraftKind::Fighter ? FighterVolume
                                 : flying.kind == AircraftKind::Recon ? ReconVolume
                                                                      : StrikeVolume;
            added = AddAircraftSound(world, sound, flying.kind, rig.Value().root, volume);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    for (rocks::uint32 wing = 0; wing < SkyCarrierFlybyWings; ++wing) {
        auto rig = SpawnAircraft(world, fleet, AircraftKind::Fighter, Placed(ShipOrigin),
                                 rocks::ObjectHandle{}, AircraftState::Flying);
        if (!rig) {
            return Made::Failure(rig.Error());
        }

        if (rig.Value().root.IsNull()) {
            break;
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion.Value(), [&rig](SkyCarrierMotion& value) noexcept {
                return value.AddFlyby(rig.Value());
            });
        if (added) {
            added = AddAircraftSound(world, sound, AircraftKind::Fighter, rig.Value().root,
                                     FlybyVolume);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    // 출격 장면의 기체다: 강습기와 앞서 나는 전투기들(SkyCarrierSortieAt의 번호 순서).
    for (rocks::uint32 index = 0; index < SkyCarrierSortieAircraft; ++index) {
        const AircraftKind kind = index == 0 ? AircraftKind::Lifter : AircraftKind::Fighter;
        auto rig = SpawnAircraft(world, fleet, kind, Placed(ShipOrigin), rocks::ObjectHandle{},
                                 AircraftState::Flying);
        if (!rig) {
            return Made::Failure(rig.Error());
        }

        rocks::Result<void> added =
            world.With<SkyCarrierMotion>(motion.Value(), [&rig](SkyCarrierMotion& value) noexcept {
                return value.AddSortie(rig.Value());
            });
        if (added && !rig.Value().root.IsNull()) {
            added =
                AddAircraftSound(world, sound, kind, rig.Value().root,
                                 index == 0 ? LifterVolume : FlybyVolume, index == 0, index == 1);
        }

        if (!added) {
            return Made::Failure(added.Error());
        }

        if (index == 0 && !rig.Value().root.IsNull()) {
            auto lamp = SpawnLamp(world, CockpitLamp, CockpitLampAt, rig.Value().root);
            if (!lamp) {
                return Made::Failure(lamp.Error());
            }
        }
    }

    if (auto deck = SpawnCatapult(world, fleet, sound, motion.Value()); !deck) {
        return Made::Failure(deck.Error());
    }

    if (auto armed = SpawnTurrets(world, manager, ship.Value(), motion.Value()); !armed) {
        return Made::Failure(armed.Error());
    }

    if (auto course = SpawnRings(world, manager, motion.Value()); !course) {
        return Made::Failure(course.Error());
    }

    if (auto boost = SpawnBoost(world, manager, motion.Value()); !boost) {
        return Made::Failure(boost.Error());
    }

    if (auto finished = world.FinishSpawning(motion.Value()); !finished) {
        return Made::Failure(finished.Error());
    }

    if (auto crew = SpawnCrew(world, manager, ship.Value(), motion.Value()); !crew) {
        return Made::Failure(crew.Error());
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

// 장면을 비추는 것 가운데 다른 액터가 바꾸는 컴포넌트다.
struct Lighting {
    rocks::ObjectHandle sun;
    rocks::ObjectHandle skyLight;
    rocks::ObjectHandle effects;
};

// 대기, 해, 하늘빛, 화면 효과다.
rocks::Result<void> SpawnLighting(rocks::World& world, Lighting& made) noexcept {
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

    made.sun = sunRoot.Value();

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

    made.skyLight = skyRoot.Value();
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

    made.effects = post.Value();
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
    // 반사의 단계는 옵션(render.ssr.quality)만 정한다. 기본값 50이면 High와 Ultra도 Medium으로
    // 돈다(픽셀마다 광선 하나라 점무늬가 보인다).
    settings.overrideScreenSpaceReflectionQuality = true;
    settings.screenSpaceReflectionQuality = 100.0f;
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
                      "stern, belly, fan, deck, lifter, sun, shooter, director or checker",
                      wanted);
    return rocks::Result<rocks::Transform>::Failure(rocks::ErrorCode::NotFound);
}

} // namespace

rocks::Result<void> PopulateSkyCarrier(rocks::World& world, bool tour, double tourStart,
                                       const char* focus, bool waitStart) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    const rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogSkyCarrier, "The sky carrier demo needs the engine asset manager "
                                         "(cooked content); the world has none");
        return Fail(rocks::ErrorCode::NotFound);
    }

    // 인물 시점은 투어 카메라를 세워 두고 찍는다(DOF와 갑판의 시각이 투어 카메라에 있다).
    SkyCarrierPortrait portrait{};
    const bool still =
        focus != nullptr && SkyCarrierPortraitOf(rocks::StringView(focus), ShipOrigin, portrait);
    if (still) {
        tour = true;
        tourStart = portrait.seconds;
        focus = "deck";
    }

    auto start = CameraStart(focus);
    if (!start) {
        return Fail(start.Error());
    }

    if (auto spawned = world.SpawnActor<rocks::PlayerStart>(rocks::SpawnParams::At(start.Value()));
        !spawned) {
        return Fail(spawned.Error());
    }

    Lighting lighting;
    if (auto lit = SpawnLighting(world, lighting); !lit) {
        return lit;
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

    if (auto set = world.With<SkyCarrierTourCamera>(camera.Value(),
                                                    [tour, tourStart, waitStart, still, &portrait,
                                                     &ship](SkyCarrierTourCamera& value) noexcept {
                                                        value.SetOrigin(ShipOrigin);
                                                        value.SetMotion(ship.Value());
                                                        if (still) {
                                                            value.SetStill(portrait.pose);
                                                        }

                                                        value.SetStartActive(tour, tourStart);
                                                        value.SetHeld(tour && waitStart);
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

    if (auto tunnel = SpawnSkyCarrierTunnel(world, *manager, ShipOrigin, camera.Value(),
                                            lighting.effects, lighting.skyLight, lighting.sun);
        !tunnel) {
        return tunnel;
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

    for (const TrackPlacement& track : Tracks) {
        auto player = world.SpawnActorDeferred<SkyCarrierTrack>();
        if (!player) {
            return Fail(player.Error());
        }

        const rocks::AssetId clip = FindAsset(*manager, track.path);
        if (auto set = world.With<SkyCarrierTrack>(
                player.Value(),
                [&camera, &clip, &track](SkyCarrierTrack& value) noexcept {
                    value.Setup(camera.Value(), clip, track.kind);
                });
            !set) {
            return Fail(set.Error());
        }

        if (auto finished = world.FinishSpawning(player.Value()); !finished) {
            return finished;
        }
    }

    auto hud = world.SpawnActorDeferred<SkyCarrierHud>();
    if (!hud) {
        return Fail(hud.Error());
    }

    const rocks::AssetId letters = FindAsset(*manager, SkyCarrierLettersPath);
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

    auto radio = world.SpawnActorDeferred<SkyCarrierRadio>();
    if (!radio) {
        return Fail(radio.Error());
    }

    if (auto set =
            world.With<SkyCarrierRadio>(radio.Value(),
                                        [&camera, &letters](SkyCarrierRadio& value) noexcept {
                                            value.Setup(camera.Value(), letters);
                                        });
        !set) {
        return Fail(set.Error());
    }

    if (auto finished = world.FinishSpawning(radio.Value()); !finished) {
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
