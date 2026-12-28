#include "MaterialShowcase.h"
#include "MaterialShowcaseExhibits.h"
#include "MaterialShowcaseLayout.h"
#include "MaterialShowcaseTour.h"
#include "MaterialShowcaseTourCamera.h"
#include "MaterialShowcaseTrack.h"
#include "SandboxSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <World/Actor.generated.h>
#include <World/Environment/ReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogMaterialShowcase{"Sandbox.Showcase"};

// 터널 노출 볼륨(20.14절)의 밝기 하한(EV100 — AutoExposureMinBrightness)이다: 터널 안에서
// 노출이 이보다 더 열리지 않아 벽이 어둡게 남고, 자동 노출은 그대로 돌아 출구가 화면을 채워 갈수록
// 따라 내려간다(최대는 기본 그대로). 값은 capture로 정했다: 바깥 적응 노출이 약 EV 1이라 EV 1이면
// 출구가 평범하고, EV -3이면 벽이 밝아 터널 느낌이 없다. 경계 혼합 거리는 UE 기본
// (PostProcessComponent::DefaultBlendRadius)이다.
constexpr float TunnelExposureMinEv100 = -2.0f;

constexpr rocks::SplineCoordinateSpace WorldSpace = rocks::SplineCoordinateSpace::World;

// 전시물(20.24절 — 옆 거리·구체 높이는 MaterialShowcaseTrack.h). 단위 cm.
constexpr rocks::uint32 ExhibitCount = MaterialShowcaseExhibitCount;
constexpr double PedestalHeight = showcase_layout::PedestalHeight;
constexpr double SphereRadius = showcase_layout::SphereRadius;
// 받침대 밑이 바닥에서 이만큼 넘게 뜨면 바닥까지 기둥을 세운다. 기둥 단면의 한 변이다.
constexpr double ExhibitPostMinGap = 5.0;
constexpr double ExhibitPostSize = 40.0;
// 이름표 판: 궤도 중심에서 전시물 쪽 옆 거리, 레일 위 높이, 위로 젖힌 각(음의 pitch가 앞면(−X)을
// 위로 든다 — 앞면은 다가오는 탑승 자리를 본다).
constexpr double PlaqueSideOffset = 150.0;
constexpr double PlaqueAboveRail = 60.0;
constexpr double PlaqueTiltDegrees = -35.0;
// SM_Cube 한 변과 바닥(SM_Plane, 한 변 100 cm)의 배율이다(1 km 정사각형).
constexpr double CubeSize = 100.0;
constexpr double FloorScale = 1000.0;
// 궤도 모양(20.24절): 레일은 궤도 중심에서 옆으로 RailGauge, 단면 RailSize, RailPieceLength
// 토막(이음매가 벌어지지 않게 RailOverlap 겹침). 침목은 레일 밑에 TieSpacing마다, 받침 기둥은 레일
// 높이가 SupportMinHeight를 넘는 곳에 SupportSpacing마다 바닥까지 세운다.
constexpr double RailGauge = 55.0;
constexpr double RailSides[] = {-1.0, 1.0};
constexpr double RailSize = 8.0;
constexpr double RailPieceLength = 200.0;
constexpr double RailOverlap = 2.0;
constexpr double TieLength = 180.0;
constexpr double TieWidth = 20.0;
constexpr double TieHeight = 10.0;
constexpr double TieSpacing = 100.0;
constexpr double SupportSize = 30.0;
constexpr double SupportSpacing = 600.0;
constexpr double SupportMinHeight = 50.0;
// 반사 capture: 전시물 주제 크기(8)마다 하나, 그 가운데 전시물의 궤도 점 위 높이다.
constexpr double ReflectionCaptureHeight = 300.0;
// 자유 이동 시작점: 코스 경계 상자 왼쪽 아래 모서리에서 바깥으로 떨어진 거리와 높이다.
constexpr double OverviewOutside = 2000.0;
constexpr double OverviewHeight = 3500.0;
// 전시물 다시 칠하기(`--showcase-focus-recolor`)의 파라미터와 값이다.
constexpr rocks::StringView RecolorParameter = "BaseColor";
constexpr rocks::LinearColor RecolorValue(0.02f, 0.6f, 0.05f, 1.0f);
// 해: directional 액터 기본 pitch −46°에 yaw를 더한다.
constexpr double SunYawDegrees = 35.0;

// 공용 에셋 경로다(make_showcase.py — TestContent/Content/Showcase, 바닥·상자는 TestContent 기본
// 메시).
constexpr const char* SpherePath = "/Game/Showcase/Meshes/SM_ShowcaseSphere";
constexpr const char* PedestalPath = "/Game/Showcase/Meshes/SM_ShowcasePedestal";
constexpr const char* PlaquePath = "/Game/Showcase/Meshes/SM_ShowcasePlaque";
constexpr const char* PedestalMaterialPath = "/Game/Showcase/Materials/MI_Pedestal";
constexpr const char* RailMaterialPath = "/Game/Showcase/Materials/MI_Chrome";
constexpr const char* SupportMaterialPath = "/Game/Showcase/Materials/MI_Ceramic";
constexpr const char* FloorMaterialPath = "/Game/Showcase/Materials/M_ShowcaseFloor";
constexpr const char* TunnelMaterialPath = "/Game/Showcase/Materials/M_ShowcaseTunnel";
constexpr const char* FloorMeshPath = "/Game/Meshes/SM_Plane";
constexpr const char* CubeMeshPath = "/Game/Meshes/SM_Cube";

// 로직 경로의 에셋 id다(에셋 관리자 — 쿠킹 매니페스트 또는 에디터 소스 색인,
// Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 3). 없으면 Error 로그를
// 남기고 null id다(그 자리를 비운다).
rocks::AssetId FindAsset(const rocks::AssetManager& manager, const char* path) noexcept {
    auto found = manager.FindByPath(rocks::StringView(path));
    if (!found) {
        rocks::Log::Error(LogMaterialShowcase,
                          "Material showcase asset {Path} was not found ({Error}); its place stays "
                          "empty (cook Programs/Sandbox/TestContent or run SandboxSource "
                          "--editor-source)",
                          path, rocks::ErrorCodeName(found.Error()));
        return rocks::AssetId{};
    }

    return found.Value();
}

rocks::Transform At(const rocks::Vec3d& location, const rocks::Quatd& rotation,
                    const rocks::Vec3d& scale) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = location;
    at.rotation = rotation;
    at.scale = scale;
    return at;
}

rocks::Transform At(const rocks::Vec3d& location, const rocks::Rotator<double>& rotation,
                    const rocks::Vec3d& scale) noexcept {
    return At(location, rotation.ToQuaternion(), scale);
}

// 메시와 머티리얼이 다 있을 때만 둔다(하나라도 없으면 FindAsset이 이미 알렸다). materials가 있으면
// 둔 머티리얼을 처음 한 번만 더한다(MaterialSystem 11.6절 MDS-4 공급 판정 입력). component는
// SpawnMesh와 같다(두지 않으면 그대로다). 오류: 스폰의 오류,
// 목록 할당 실패 OutOfMemory.
rocks::Result<void> SpawnIfFound(rocks::World& world, rocks::Array<rocks::AssetId>* materials,
                                 rocks::AssetId mesh, const rocks::Transform& at,
                                 rocks::AssetId material,
                                 rocks::ObjectHandle* component = nullptr) noexcept {
    if (mesh.IsNull() || material.IsNull()) {
        return rocks::Result<void>::Success();
    }

    if (auto spawned = SpawnMesh(world, mesh, at, material, component); !spawned) {
        return spawned;
    }

    if (materials == nullptr) {
        return rocks::Result<void>::Success();
    }

    for (const rocks::AssetId& known : *materials) {
        if (known == material) {
            return rocks::Result<void>::Success();
        }
    }

    return materials->TryEmplaceBack(material)
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

// 수평 방향 direction(z는 무시)을 보는 yaw(도)다.
double YawOf(const rocks::Vec3d& direction) noexcept {
    return rocks::math::RadiansToDegrees(rocks::math::Atan2(direction.y, direction.x));
}

// 경로의 마지막 마디(마지막 '/' 뒤)다.
rocks::StringView LastPathSegment(const char* path) noexcept {
    const char* segment = path;
    for (const char* at = path; *at != '\0'; ++at) {
        if (*at == '/') {
            segment = at + 1;
        }
    }

    return rocks::StringView(segment);
}

// 궤도 거리 한 곳의 틀이다(레일 윗면 위치, 회전, up, 오른쪽 — 월드).
struct TrackFrame {
    rocks::Vec3d location;
    rocks::Quatd rotation;
    rocks::Vec3d up;
    rocks::Vec3d right;
};

rocks::Result<TrackFrame> FrameAt(rocks::World& world, rocks::ObjectHandle track,
                                  double distance) noexcept {
    return world.With<rocks::SplineComponent>(
        track, [distance](rocks::SplineComponent& spline) noexcept {
            return TrackFrame{spline.LocationAtDistanceAlongSpline(distance, WorldSpace),
                              spline.QuaternionAtDistanceAlongSpline(distance, WorldSpace),
                              spline.UpVectorAtDistanceAlongSpline(distance, WorldSpace),
                              spline.RightVectorAtDistanceAlongSpline(distance, WorldSpace)};
        });
}

// 전시물 한 자리다(20.24절): 궤도 거리, 레일 윗면 궤도 점, 궤도에서 전시물 쪽 수평 단위 벡터,
// 구체 중심, 전시물이 바라보는 탑승 자리(showcase_tour::ExhibitFacingLead 앞 — 레일 + 좌석 높이)다.
struct ExhibitPlace {
    double distance = 0.0;
    rocks::Vec3d rail;
    rocks::Vec3d outward;
    rocks::Vec3d sphere;
    rocks::Vec3d viewer;
};

// index번째 전시물 자리다: 역 구간(터널과 앞뒤 StationMargin) 밖 궤도를 같은 간격으로 나눈 칸의
// 가운데, 짝수 index는 왼쪽(−오른쪽 벡터)이다. 오류: 궤도 조회 오류, 수평 오른쪽 벡터가 0.
rocks::Result<ExhibitPlace> ExhibitPlaceAt(rocks::World& world, rocks::ObjectHandle track,
                                           const MaterialShowcaseRide& ride,
                                           rocks::uint32 index) noexcept {
    const double zoneStart = ride.launchEnd + showcase_track::StationMargin;
    const double zoneEnd = ride.brakeStart - showcase_track::StationMargin;
    const double spacing = (zoneEnd - zoneStart) / static_cast<double>(ExhibitCount);
    ExhibitPlace place;
    place.distance = zoneStart + (static_cast<double>(index) + 0.5) * spacing;
    auto frame = FrameAt(world, track, place.distance);
    if (!frame) {
        return rocks::Result<ExhibitPlace>::Failure(frame.Error());
    }

    const rocks::Vec3d flat(frame.Value().right.x, frame.Value().right.y, 0.0);
    auto right = flat.TryNormalize();
    if (!right) {
        return rocks::Result<ExhibitPlace>::Failure(right.Error());
    }

    const double side = index % 2 == 0 ? -1.0 : 1.0;
    place.rail = frame.Value().location;
    place.outward = right.Value() * side;
    place.sphere = place.rail + place.outward * showcase_track::ExhibitSideOffset +
                   rocks::Vec3d(0.0, 0.0, showcase_track::ExhibitSphereAboveRail);
    auto approach = FrameAt(world, track, place.distance - showcase_tour::ExhibitFacingLead);
    if (!approach) {
        return rocks::Result<ExhibitPlace>::Failure(approach.Error());
    }

    place.viewer = approach.Value().location + approach.Value().up * showcase_tour::SeatHeight;
    return rocks::Result<ExhibitPlace>::Success(place);
}

// 궤도(20.24절)를 스폰한다: 액터 root에 닫힌 SplineComponent(생성 헤더의 점·up 벡터)다.
rocks::Result<rocks::ObjectHandle> SpawnTrack(rocks::World& world) noexcept {
    auto actor = world.SpawnActor<rocks::Actor>();
    if (!actor) {
        return rocks::Result<rocks::ObjectHandle>::Failure(actor.Error());
    }

    auto spline = world.AddComponent<rocks::SplineComponent>(actor.Value());
    if (!spline) {
        return rocks::Result<rocks::ObjectHandle>::Failure(spline.Error());
    }

    const rocks::ObjectHandle track = spline.Value();
    if (auto rooted = world.With<rocks::Actor>(
            actor.Value(),
            [track](rocks::Actor& owner) noexcept { return owner.SetRootComponent(track); });
        !rooted) {
        return rocks::Result<rocks::ObjectHandle>::Failure(rooted.Error());
    }

    auto shaped = world.With<rocks::SplineComponent>(
        track, [](rocks::SplineComponent& path) noexcept -> rocks::Result<void> {
            rocks::Vec3d points[showcase_track::PointCount];
            for (rocks::uint32 i = 0; i < showcase_track::PointCount; ++i) {
                points[i] = rocks::Vec3d(showcase_track::Points[i][0], showcase_track::Points[i][1],
                                         showcase_track::Points[i][2]);
            }

            if (auto set = path.SetSplinePoints(rocks::Span<const rocks::Vec3d>(points), WorldSpace,
                                                false);
                !set) {
                return set;
            }

            for (rocks::uint32 i = 0; i < showcase_track::PointCount; ++i) {
                const rocks::Vec3d up(showcase_track::UpVectors[i][0],
                                      showcase_track::UpVectors[i][1],
                                      showcase_track::UpVectors[i][2]);
                if (auto set = path.SetUpVectorAtSplinePoint(static_cast<rocks::int32>(i), up,
                                                             WorldSpace, false);
                    !set) {
                    return set;
                }
            }

            path.SetClosedLoop(true, false);
            path.UpdateSpline();
            return rocks::Result<void>::Success();
        });
    if (!shaped) {
        return rocks::Result<rocks::ObjectHandle>::Failure(shaped.Error());
    }

    return rocks::Result<rocks::ObjectHandle>::Success(track);
}

// 궤도의 속도 계획이다: 0이 정차점(점 0), 터널 출구 점까지 가속, 터널 안쪽 끝 점부터 감속.
rocks::Result<MaterialShowcaseRide> RideOf(rocks::World& world,
                                           rocks::ObjectHandle track) noexcept {
    return world.With<rocks::SplineComponent>(
        track, [](rocks::SplineComponent& path) noexcept -> rocks::Result<MaterialShowcaseRide> {
            auto launchEnd = path.DistanceAlongSplineAtSplinePoint(
                static_cast<rocks::int32>(showcase_track::TunnelExitPoint));
            auto brakeStart = path.DistanceAlongSplineAtSplinePoint(
                static_cast<rocks::int32>(showcase_track::TunnelEntryPoint));
            if (!launchEnd || !brakeStart) {
                return rocks::Result<MaterialShowcaseRide>::Failure(
                    !launchEnd ? launchEnd.Error() : brakeStart.Error());
            }

            MaterialShowcaseRide ride;
            ride.length = path.SplineLength();
            ride.launchEnd = launchEnd.Value();
            ride.brakeStart = brakeStart.Value();
            return rocks::Result<MaterialShowcaseRide>::Success(ride);
        });
}

// 카메라 시작점이다: focus가 없으면 코스 밖 위에서 코스 가운데를 내려다보고, 있으면 그 전시물이
// 바라보는 탑승 자리(showcase_tour::ExhibitFacingLead 앞)에서 구체 중심을 본다(20.23·20.24절). 맵
// 테이블에 없는 이름은 Error 로그와 NotFound다.
rocks::Result<rocks::Transform> CameraStart(rocks::World& world, rocks::ObjectHandle track,
                                            const MaterialShowcaseRide& ride,
                                            const char* focus) noexcept {
    if (focus == nullptr) {
        const rocks::Vec3d eye(showcase_track::CourseMinX - OverviewOutside,
                               showcase_track::CourseMinY - OverviewOutside, OverviewHeight);
        const rocks::Vec3d center((showcase_track::CourseMinX + showcase_track::CourseMaxX) * 0.5,
                                  (showcase_track::CourseMinY + showcase_track::CourseMaxY) * 0.5,
                                  0.0);
        return rocks::Result<rocks::Transform>::Success(
            At(eye, rocks::Rotator<double>::FromDirection(center - eye), rocks::Vec3d::One()));
    }

    const rocks::StringView wanted(focus);
    for (rocks::uint32 index = 0; index < ExhibitCount; ++index) {
        if (LastPathSegment(MaterialShowcaseExhibits[index].material) != wanted) {
            continue;
        }

        auto place = ExhibitPlaceAt(world, track, ride, index);
        if (!place) {
            return rocks::Result<rocks::Transform>::Failure(place.Error());
        }

        const rocks::Vec3d eye = place.Value().viewer;
        return rocks::Result<rocks::Transform>::Success(
            At(eye, rocks::Rotator<double>::FromDirection(place.Value().sphere - eye),
               rocks::Vec3d::One()));
    }

    rocks::Log::Error(LogMaterialShowcase,
                      "--showcase-focus {Name} is not a showcase exhibit; give a material name "
                      "from the exhibit table such as MI_WaterClear",
                      wanted);
    return rocks::Result<rocks::Transform>::Failure(rocks::ErrorCode::NotFound);
}

// 탑승 카메라를 스폰한다(20.24절 — T 키로 켤 수 있게 늘 둔다). startActive면 startSeconds초
// 자리(0이면 역 정차)부터 탄다.
rocks::Result<void> SpawnTourCamera(rocks::World& world, bool startActive, double startSeconds,
                                    rocks::ObjectHandle track,
                                    const MaterialShowcaseRide& ride) noexcept {
    auto tour = world.SpawnActorDeferred<MaterialShowcaseTourCamera>();
    if (!tour) {
        return rocks::Result<void>::Failure(tour.Error());
    }

    (void)world.With<MaterialShowcaseTourCamera>(
        tour.Value(),
        [startActive, startSeconds, track, &ride](MaterialShowcaseTourCamera& camera) noexcept {
            camera.SetTrack(track, ride);
            camera.SetStartActive(startActive, startSeconds);
        });
    if (auto finished = world.FinishSpawning(tour.Value()); !finished) {
        return finished;
    }

    rocks::Log::Info(LogMaterialShowcase,
                     "Material showcase ride: {Seconds} s loop from the station, {State} (T "
                     "toggles)",
                     MaterialShowcaseRideLapSeconds(ride), startActive ? "on" : "off");
    return rocks::Result<void>::Success();
}

// 레일 둘·침목·받침 기둥(20.24절)을 SM_Cube로 놓는다.
rocks::Result<void> SpawnTrackParts(rocks::World& world, const rocks::AssetManager& manager,
                                    rocks::Array<rocks::AssetId>* materials,
                                    rocks::ObjectHandle track,
                                    const MaterialShowcaseRide& ride) noexcept {
    const rocks::AssetId cube = FindAsset(manager, CubeMeshPath);
    const rocks::AssetId railMaterial = FindAsset(manager, RailMaterialPath);
    const rocks::AssetId tieMaterial = FindAsset(manager, PedestalMaterialPath);
    const rocks::AssetId supportMaterial = FindAsset(manager, SupportMaterialPath);
    for (double start = 0.0; start < ride.length; start += RailPieceLength) {
        const double piece = rocks::math::Min(RailPieceLength, ride.length - start);
        auto frame = FrameAt(world, track, start + piece * 0.5);
        if (!frame) {
            return rocks::Result<void>::Failure(frame.Error());
        }

        const TrackFrame& at = frame.Value();
        const rocks::Vec3d scale((piece + RailOverlap) / CubeSize, RailSize / CubeSize,
                                 RailSize / CubeSize);
        for (const double side : RailSides) {
            const rocks::Vec3d center =
                at.location + at.right * (side * RailGauge) - at.up * (RailSize * 0.5);
            if (auto spawned = SpawnIfFound(world, materials, cube, At(center, at.rotation, scale),
                                            railMaterial);
                !spawned) {
                return spawned;
            }
        }
    }

    const rocks::Vec3d tieScale(TieWidth / CubeSize, TieLength / CubeSize, TieHeight / CubeSize);
    for (double distance = 0.0; distance < ride.length; distance += TieSpacing) {
        auto frame = FrameAt(world, track, distance);
        if (!frame) {
            return rocks::Result<void>::Failure(frame.Error());
        }

        const TrackFrame& at = frame.Value();
        const rocks::Vec3d center = at.location - at.up * (RailSize + TieHeight * 0.5);
        if (auto spawned = SpawnIfFound(world, materials, cube, At(center, at.rotation, tieScale),
                                        tieMaterial);
            !spawned) {
            return spawned;
        }

        // 받침 기둥은 침목 밑에서 바닥까지다.
        const bool supportHere = rocks::math::Fmod(distance, SupportSpacing) < TieSpacing * 0.5 &&
                                 at.location.z > SupportMinHeight;
        if (supportHere) {
            const double height = center.z - TieHeight * 0.5;
            const rocks::Vec3d post(center.x, center.y, height * 0.5);
            const rocks::Vec3d postScale(SupportSize / CubeSize, SupportSize / CubeSize,
                                         height / CubeSize);
            const rocks::Rotator<double> yaw(0.0, YawOf(at.right), 0.0);
            if (auto spawned =
                    SpawnIfFound(world, materials, cube, At(post, yaw, postScale), supportMaterial);
                !spawned) {
                return spawned;
            }
        }
    }

    return rocks::Result<void>::Success();
}

// 역(20.24절): 터널 상자 넷(바닥 판·양 벽·천장 — 양쪽 끝은 튼다)과 오른쪽(+Y) 벽을 따라 승강장이다.
// 축은 궤도 아래 직선(+X)이다.
rocks::Result<void> SpawnStation(rocks::World& world, const rocks::AssetManager& manager,
                                 rocks::Array<rocks::AssetId>* materials) noexcept {
    const rocks::AssetId cube = FindAsset(manager, CubeMeshPath);
    const rocks::AssetId material = FindAsset(manager, TunnelMaterialPath);
    const rocks::AssetId platformMaterial = FindAsset(manager, PedestalMaterialPath);
    const double wall = showcase_layout::TunnelWallThickness;
    const double length = showcase_layout::TunnelLength;
    const double width = showcase_layout::TunnelWidth;
    const double height = showcase_layout::TunnelHeight;
    const double centerX = showcase_track::TunnelExitX - length * 0.5;
    const double axisY = showcase_track::TunnelAxisY;
    const double outerWidth = width + 2.0 * wall;
    const double floorThickness = showcase_layout::TunnelFloorThickness;
    struct Box {
        rocks::Vec3d center;
        rocks::Vec3d size;
    };

    const Box boxes[] = {
        {rocks::Vec3d(centerX, axisY, floorThickness * 0.5),
         rocks::Vec3d(length, width, floorThickness)},
        {rocks::Vec3d(centerX, axisY - (width + wall) * 0.5, (height + wall) * 0.5),
         rocks::Vec3d(length, wall, height + wall)},
        {rocks::Vec3d(centerX, axisY + (width + wall) * 0.5, (height + wall) * 0.5),
         rocks::Vec3d(length, wall, height + wall)},
        {rocks::Vec3d(centerX, axisY, height + wall * 0.5), rocks::Vec3d(length, outerWidth, wall)},
    };
    for (const Box& box : boxes) {
        const rocks::Transform at =
            At(box.center, rocks::Rotator<double>(), box.size * (1.0 / CubeSize));
        if (auto spawned = SpawnIfFound(world, materials, cube, at, material); !spawned) {
            return spawned;
        }
    }

    const double platformWidth = showcase_layout::StationPlatformWidth;
    const double platformHeight = showcase_layout::StationPlatformHeight;
    const rocks::Vec3d platformCenter(centerX, axisY + (width - platformWidth) * 0.5,
                                      platformHeight * 0.5);
    const rocks::Vec3d platformSize(length, platformWidth, platformHeight);
    return SpawnIfFound(
        world, materials, cube,
        At(platformCenter, rocks::Rotator<double>(), platformSize * (1.0 / CubeSize)),
        platformMaterial);
}

// 터널 안쪽을 덮는 노출 볼륨(20.14절 — UE PostProcessVolume 배치)이다. 상자 형상을 root로 두고
// 후처리 볼륨을 붙인다(경계 있음 — 부모 형상까지 거리로 혼합).
rocks::Result<void> SpawnTunnelExposureVolume(rocks::World& world) noexcept {
    auto actor = world.SpawnActor<rocks::Actor>();
    if (!actor) {
        return rocks::Result<void>::Failure(actor.Error());
    }

    auto box = world.AddComponent<rocks::BoxComponent>(actor.Value());
    if (!box) {
        return rocks::Result<void>::Failure(box.Error());
    }

    auto volume = world.AddComponent<rocks::PostProcessComponent>(actor.Value());
    if (!volume) {
        return rocks::Result<void>::Failure(volume.Error());
    }

    const double length = showcase_layout::TunnelLength;
    const rocks::Vec3d center(showcase_track::TunnelExitX - length * 0.5,
                              showcase_track::TunnelAxisY, showcase_layout::TunnelHeight * 0.5);
    const rocks::Vec3d extent(length * 0.5, showcase_layout::TunnelWidth * 0.5,
                              showcase_layout::TunnelHeight * 0.5);
    rocks::Result<void> shaped = world.With<rocks::BoxComponent>(
        box.Value(), [&center, &extent](rocks::BoxComponent& shape) noexcept {
            if (auto sized = shape.SetBoxExtent(extent); !sized) {
                return sized;
            }

            return shape.SetRelativeLocation(center);
        });
    if (!shaped) {
        return shaped;
    }

    rocks::PostProcessSettings settings;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = TunnelExposureMinEv100;
    const rocks::ObjectHandle shapeHandle = box.Value();
    return world.With<rocks::PostProcessComponent>(
        volume.Value(), [&settings, shapeHandle](rocks::PostProcessComponent& post) noexcept {
            post.SetUnbound(false);
            if (auto set = post.SetSettings(settings); !set) {
                return set;
            }

            return post.AttachTo(shapeHandle);
        });
}

// component의 슬롯 0을 런타임 머티리얼로 바꾸고 BaseColor를 초록으로 정한다. 부모를 읽기 전이라
// 값은 적어 두고 읽힌 뒤 그려진다. 오류: World에 이름 pool이나 런타임 머티리얼 접점이 없음
// NotReady, 만들기·값 쓰기의 오류.
rocks::Result<void> RecolorExhibit(rocks::World& world, rocks::ObjectHandle component) noexcept {
    rocks::NamePool* const names = world.Objects().Names();
    rocks::RenderMaterialScene* const materials = world.GetRenderMaterialScene();
    if (names == nullptr || materials == nullptr) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotReady);
    }

    auto parameter = names->TryIntern(RecolorParameter);
    if (!parameter) {
        return rocks::Result<void>::Failure(parameter.Error());
    }

    auto made = world.With<rocks::StaticMeshComponent>(
        component,
        [](rocks::StaticMeshComponent& mesh) noexcept { return mesh.CreateRuntimeMaterial(0); });
    return made ? materials->SetVector(made.Value(), parameter.Value(), RecolorValue)
                : rocks::Result<void>::Failure(made.Error());
}

// 전시물(받침 기둥·받침대·구체·이름표 판), 주제마다 반사 capture, 바닥이다(20.24절). 구체 중심은
// spheres에 남긴다(탑승 경로 검사). recolor가 있으면 그 이름의 전시물 구체를 다시 칠한다.
rocks::Result<void> SpawnExhibits(rocks::World& world, const rocks::AssetManager& manager,
                                  rocks::Array<rocks::AssetId>* materials,
                                  rocks::ObjectHandle track, const MaterialShowcaseRide& ride,
                                  const char* recolor,
                                  rocks::Vec3d (&spheres)[MaterialShowcaseExhibitCount]) noexcept {
    const rocks::AssetId sphere = FindAsset(manager, SpherePath);
    const rocks::AssetId pedestal = FindAsset(manager, PedestalPath);
    const rocks::AssetId plaque = FindAsset(manager, PlaquePath);
    const rocks::AssetId pedestalMaterial = FindAsset(manager, PedestalMaterialPath);
    const rocks::AssetId cube = FindAsset(manager, CubeMeshPath);
    const rocks::Vec3d one = rocks::Vec3d::One();
    for (rocks::uint32 index = 0; index < ExhibitCount; ++index) {
        auto found = ExhibitPlaceAt(world, track, ride, index);
        if (!found) {
            return rocks::Result<void>::Failure(found.Error());
        }

        const ExhibitPlace& place = found.Value();
        const MaterialShowcaseExhibit& exhibit = MaterialShowcaseExhibits[index];
        spheres[index] = place.sphere;
        const double base = place.sphere.z - SphereRadius - PedestalHeight;
        if (base > ExhibitPostMinGap) {
            const rocks::Vec3d post(place.sphere.x, place.sphere.y, base * 0.5);
            const rocks::Vec3d postScale(ExhibitPostSize / CubeSize, ExhibitPostSize / CubeSize,
                                         base / CubeSize);
            if (auto spawned =
                    SpawnIfFound(world, materials, cube,
                                 At(post, rocks::Rotator<double>(), postScale), pedestalMaterial);
                !spawned) {
                return spawned;
            }
        }

        const rocks::Transform stand =
            At(rocks::Vec3d(place.sphere.x, place.sphere.y, base), rocks::Rotator<double>(), one);
        if (auto spawned = SpawnIfFound(world, materials, pedestal, stand, pedestalMaterial);
            !spawned) {
            return spawned;
        }

        // 구체 로컬 −Y(눈의 앞 — UV 이음매 u = 0인 +Y의 반대)가 다가오는 탑승 자리를 보게 돌린다:
        // yaw ψ가 −Y를 (sin ψ, −cos ψ)로 보낸다.
        const rocks::Vec3d toViewer = place.viewer - place.sphere;
        const double sphereYaw =
            rocks::math::RadiansToDegrees(rocks::math::Atan2(toViewer.x, -toViewer.y));
        const rocks::Transform ball =
            At(place.sphere, rocks::Rotator<double>(0.0, sphereYaw, 0.0), one);
        rocks::ObjectHandle ballComponent;
        if (auto spawned = SpawnIfFound(world, materials, sphere, ball,
                                        FindAsset(manager, exhibit.material), &ballComponent);
            !spawned) {
            return spawned;
        }

        if (recolor != nullptr && !ballComponent.IsNull() &&
            LastPathSegment(exhibit.material) == rocks::StringView(recolor)) {
            if (auto recolored = RecolorExhibit(world, ballComponent); !recolored) {
                rocks::Log::Error(
                    LogMaterialShowcase, "Showcase exhibit {Name} could not be recolored ({Error})",
                    rocks::StringView(recolor), rocks::ErrorCodeName(recolored.Error()));
                return recolored;
            }
        }

        // 이름표 판 앞면(−X)이 다가오는 탑승 자리를 보게 +X를 그 반대쪽으로 돌린다.
        const rocks::Vec3d labelAt =
            place.rail + place.outward * PlaqueSideOffset + rocks::Vec3d(0.0, 0.0, PlaqueAboveRail);
        const rocks::Transform label =
            At(labelAt,
               rocks::Rotator<double>(PlaqueTiltDegrees, YawOf(labelAt - place.viewer), 0.0), one);
        if (auto spawned =
                SpawnIfFound(world, materials, plaque, label, FindAsset(manager, exhibit.label));
            !spawned) {
            return spawned;
        }

        // 주제 크기마다 가운데 전시물의 궤도 점 위에 반사 capture 하나(컴포넌트 기본 영향 반경)다.
        if (index % MaterialShowcaseThemeSize == MaterialShowcaseThemeSize / 2) {
            const rocks::Transform capture =
                At(place.rail + rocks::Vec3d(0.0, 0.0, ReflectionCaptureHeight),
                   rocks::Rotator<double>(), one);
            if (auto spawned = world.SpawnActor<rocks::SphereReflectionCapture>(
                    rocks::SpawnParams::At(capture));
                !spawned) {
                return rocks::Result<void>::Failure(spawned.Error());
            }
        }
    }

    const rocks::Transform floor = At(rocks::Vec3d(0.0, 0.0, 0.0), rocks::Rotator<double>(),
                                      rocks::Vec3d(FloorScale, FloorScale, 1.0));
    return SpawnIfFound(world, materials, FindAsset(manager, FloorMeshPath), floor,
                        FindAsset(manager, FloorMaterialPath));
}

// 탑승 경로 검사(20.24절 — 시험이 이 줄을 읽는다)다: 한 바퀴를 표본 간격마다 재어 최대 이동,
// 가장 가까운 구체 중심 거리, 지난 전시물 수, 이음매를 한 줄로 남긴다. 한계를 넘으면 Error다.
void LogRideCheck(rocks::World& world, rocks::ObjectHandle track, const MaterialShowcaseRide& ride,
                  const rocks::Vec3d (&spheres)[MaterialShowcaseExhibitCount]) noexcept {
    const double lap = MaterialShowcaseRideLapSeconds(ride);
    const double sample = showcase_tour::SampleSeconds;
    const double stepLimit = showcase_tour::MaxSpeed * sample;
    const double clearance = SphereRadius + showcase_tour::SphereClearance;
    bool passed[MaterialShowcaseExhibitCount]{};
    double longestStep = 0.0;
    double nearest = rocks::NumericLimits<double>::Max();
    bool readable = true;
    rocks::Vec3d previous;
    const auto locate = [&world, track, &readable](double distance) noexcept {
        auto pose = world.With<rocks::SplineComponent>(
            track, [distance](rocks::SplineComponent& path) noexcept {
                return MaterialShowcaseRidePoseAt(path, distance);
            });
        readable = readable && pose.IsOk();
        return pose ? pose.Value().location : rocks::Vec3d();
    };
    const rocks::uint32 samples = static_cast<rocks::uint32>(lap / sample);
    for (rocks::uint32 i = 0; i <= samples; ++i) {
        const rocks::Vec3d at = locate(MaterialShowcaseRideDistanceAt(ride, i * sample));
        if (i > 0) {
            longestStep = rocks::math::Max(longestStep, (at - previous).Length());
        }

        previous = at;
        for (rocks::uint32 index = 0; index < ExhibitCount; ++index) {
            const double distance = (at - spheres[index]).Length();
            nearest = rocks::math::Min(nearest, distance);
            passed[index] = passed[index] || distance <= showcase_tour::PassReach;
        }
    }

    rocks::uint32 passedCount = 0;
    for (const bool exhibit : passed) {
        passedCount += exhibit ? 1u : 0u;
    }

    const double seam =
        (locate(MaterialShowcaseRideDistanceAt(ride, 0.0)) - locate(ride.length)).Length();
    const bool within = readable && longestStep <= stepLimit && nearest > clearance &&
                        passedCount == ExhibitCount && seam <= showcase_tour::SeamTolerance;
    if (within) {
        rocks::Log::Info(
            LogMaterialShowcase,
            "Material showcase ride check: {Lap} s lap, at most {Step} cm per {Sample} "
            "s (limit {StepLimit}), {Nearest} cm from every sphere center (limit "
            "{Clearance}), passes {Passed} of {Count} exhibits, seam {Seam} cm: within "
            "limits",
            lap, longestStep, sample, stepLimit, nearest, clearance, passedCount, ExhibitCount,
            seam);
    } else {
        rocks::Log::Error(LogMaterialShowcase,
                          "Material showcase ride check: {Lap} s lap, at most {Step} cm per "
                          "{Sample} s (limit {StepLimit}), {Nearest} cm from every sphere center "
                          "(limit {Clearance}), passes {Passed} of {Count} exhibits, seam {Seam} "
                          "cm, track readable {Readable}: out of limits",
                          lap, longestStep, sample, stepLimit, nearest, clearance, passedCount,
                          ExhibitCount, seam, readable);
    }
}

} // namespace

rocks::Result<void> PopulateMaterialShowcase(rocks::World& world, bool tour, double tourStart,
                                             SandboxSky sky, const char* focus, bool recolorFocus,
                                             rocks::Array<rocks::AssetId>* materials) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogMaterialShowcase,
                          "The material showcase needs the engine asset manager (cooked content); "
                          "the world has none");
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    auto track = SpawnTrack(world);
    if (!track) {
        return rocks::Result<void>::Failure(track.Error());
    }

    auto ride = RideOf(world, track.Value());
    if (!ride) {
        return rocks::Result<void>::Failure(ride.Error());
    }

    auto start = CameraStart(world, track.Value(), ride.Value(), focus);
    if (!start) {
        return rocks::Result<void>::Failure(start.Error());
    }

    if (auto spawned = world.SpawnActor<rocks::PlayerStart>(rocks::SpawnParams::At(start.Value()));
        !spawned) {
        return rocks::Result<void>::Failure(spawned.Error());
    }

    if (auto environment = SpawnSkyEnvironment(world, sky); !environment) {
        return environment;
    }

    // HDRI 하늘은 해를 스스로 둔다(Renderer 28.10.2절).
    if (!SkySpawnsSun(sky)) {
        if (auto sun = SpawnLight<rocks::DirectionalLight>(
                world, rocks::Vec3d(0.0, 0.0, 500.0),
                rocks::Rotator<double>(0.0, SunYawDegrees, 0.0));
            !sun) {
            return sun;
        }
    }

    rocks::Log::Info(LogMaterialShowcase,
                     "Material showcase: {Count} exhibits along a {Length} m coaster track",
                     ExhibitCount, ride.Value().length / 100.0);
    if (auto parts = SpawnTrackParts(world, *manager, materials, track.Value(), ride.Value());
        !parts) {
        return parts;
    }

    if (auto station = SpawnStation(world, *manager, materials); !station) {
        return station;
    }

    if (auto exposure = SpawnTunnelExposureVolume(world); !exposure) {
        return exposure;
    }

    rocks::Vec3d spheres[MaterialShowcaseExhibitCount];
    if (auto exhibits = SpawnExhibits(world, *manager, materials, track.Value(), ride.Value(),
                                      recolorFocus ? focus : nullptr, spheres);
        !exhibits) {
        return exhibits;
    }

    LogRideCheck(world, track.Value(), ride.Value(), spheres);
    return SpawnTourCamera(world, tour, tourStart, track.Value(), ride.Value());
}

} // namespace sandbox
