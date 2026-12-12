#include "MaterialShowcase.h"
#include "MaterialShowcaseExhibits.h"
#include "MaterialShowcaseLayout.h"
#include "MaterialShowcaseTour.h"
#include "MaterialShowcaseTourCamera.h"
#include "SandboxSpawn.h"

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <World/Actor.generated.h>
#include <World/Environment/ReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.h>
#include <World/Lights/DirectionalLight.generated.h>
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

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogMaterialShowcase{"Sandbox.Showcase"};

// 터널 노출 볼륨(20.14절)의 밝기 하한(EV100 — AutoExposureMinBrightness)이다: 터널 안에서
// 노출이 이보다 더 열리지 않아 벽이 어둡게 남고, 자동 노출은 그대로 돌아 출구가 화면을 채워 갈수록
// 따라 내려간다(최대는 기본 그대로). 값은 capture로 정했다: 바깥 적응 노출이 약 EV 1이라 EV 1이면
// 출구가 평범하고, EV -3이면 벽이 밝아 터널 느낌이 없다. 경계 혼합 거리는 UE 기본
// (PostProcessComponent::DefaultBlendRadius)이다.
constexpr float TunnelExposureMinEv100 = -2.0f;

// 전시대 배치다(20.3절 — 투어와 같이 쓰는 값은 MaterialShowcaseLayout.h). 단위 cm.
constexpr rocks::uint32 ShowcaseRows = showcase_layout::Rows;
constexpr rocks::uint32 ShowcaseColumns = showcase_layout::Columns;
constexpr double RowSpacing = showcase_layout::RowSpacing;
constexpr double PedestalHeight = showcase_layout::PedestalHeight;
constexpr double SphereRadius = showcase_layout::SphereRadius;
// 구체 UV 이음매(u = 0, 메시 +Y)를 카메라 반대쪽(+X)으로 돌린다.
constexpr double SphereYawDegrees = -90.0;
// 이름표 판: 받침대 중심에서 카메라 쪽으로 떨어진 거리, 판 중심 높이, 위로 젖힌 각(음의 pitch가
// 앞면(−X)을 위로 든다).
constexpr double PlaqueOffset = 80.0;
constexpr double PlaqueHeight = 13.0;
constexpr double PlaqueTiltDegrees = -35.0;
// 단(SM_Cube, 한 변 100 cm, 중심 원점)의 Y 폭이다: 전시대 폭에 양옆 여유를 더한다.
constexpr double CubeSize = 100.0;
constexpr double PlatformSideMargin = 50.0;
constexpr double PlatformWidth = showcase_layout::RowWidth + 2.0 * PlatformSideMargin;
// 바닥(SM_Plane, 한 변 100 cm)의 배율이다(1 km 정사각형).
constexpr double FloorScale = 1000.0;
// 반사 capture는 주제마다 하나(20.20절 — 한 줄에 둘), 줄 앞 트인 공간(구체 줄에서 카메라 쪽으로
// 150 cm, 단 위 160 cm — 구체 꼭대기보다 30 cm 위, Y는 그 주제 가운데)에 둔다. 줄 가운데 구체 높이에 두면 가운데 두 구체가 capture 큐브를 크게
// 덮어 금속 구가 옆 방향에 그 구(검은 Rubber)를 비춘다(20.3절).
constexpr double ReflectionCaptureForward = 150.0;
constexpr double ReflectionCaptureHeight = 160.0;
// 해: directional 액터 기본 pitch −46°에 yaw를 더해 카메라 왼쪽 뒤에서 비춘다.
constexpr double SunYawDegrees = 35.0;

// 공용 에셋 경로다(make_showcase.py — TestContent/Content/Showcase, 바닥·단은 TestContent 기본
// 메시).
constexpr const char* SpherePath = "/Game/Showcase/Meshes/SM_ShowcaseSphere";
constexpr const char* PedestalPath = "/Game/Showcase/Meshes/SM_ShowcasePedestal";
constexpr const char* PlaquePath = "/Game/Showcase/Meshes/SM_ShowcasePlaque";
constexpr const char* PedestalMaterialPath = "/Game/Showcase/Materials/MI_Pedestal";
constexpr const char* FloorMaterialPath = "/Game/Showcase/Materials/M_ShowcaseFloor";
constexpr const char* TunnelMaterialPath = "/Game/Showcase/Materials/M_ShowcaseTunnel";
constexpr const char* FloorMeshPath = "/Game/Meshes/SM_Plane";
constexpr const char* PlatformMeshPath = "/Game/Meshes/SM_Cube";

// 로직 경로의 에셋 id다. 없으면 Error 로그를 남기고 null id다(그 자리를 비운다).
rocks::AssetId FindAsset(const rocks::AssetLoader& loader, const char* path) noexcept {
    auto found = loader.FindByPath(rocks::StringView(path));
    if (!found) {
        rocks::Log::Error(LogMaterialShowcase,
                          "Material showcase asset {Path} was not found in the cooked manifest "
                          "({Error}); its place stays empty (cook Programs/Sandbox/TestContent)",
                          path, rocks::ErrorCodeName(found.Error()));
        return rocks::AssetId{};
    }

    return found.Value();
}

rocks::Transform At(const rocks::Vec3d& location, const rocks::Rotator<double>& rotation,
                    const rocks::Vec3d& scale) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = location;
    at.rotation = rotation.ToQuaternion();
    at.scale = scale;
    return at;
}

// 메시와 머티리얼이 다 있을 때만 둔다(하나라도 없으면 FindAsset이 이미 알렸다).
rocks::Result<void> SpawnIfFound(rocks::World& world, rocks::AssetId mesh,
                                 const rocks::Transform& at, rocks::AssetId material) noexcept {
    if (mesh.IsNull() || material.IsNull()) {
        return rocks::Result<void>::Success();
    }

    return SpawnMesh(world, mesh, at, material);
}

double RowX(rocks::uint32 row) noexcept {
    return showcase_layout::RowX(row);
}

double RowBase(rocks::uint32 row) noexcept {
    return showcase_layout::RowBase(row);
}

double ColumnY(rocks::uint32 column) noexcept {
    return showcase_layout::ColumnY(column);
}

// 전시물 바로 보기(20.23절): 구체 중심에서 −X 거리·위 높이(cm)와 구체 중심을 보는 pitch(atan(30 ÷ 200))다.
constexpr double FocusDistance = 200.0;
constexpr double FocusHeight = 30.0;
constexpr double FocusPitchDegrees = -8.5;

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

// 카메라 시작점이다: focus가 없으면 전경, 있으면 그 전시물 구체 앞(20.23절). 맵 표에 없는 이름은
// Error 로그와 NotFound다.
rocks::Result<rocks::Transform> CameraStart(const char* focus) noexcept {
    if (focus == nullptr) {
        return rocks::Result<rocks::Transform>::Success(
            At(rocks::Vec3d(showcase_layout::CameraX, 0.0, showcase_layout::CameraZ),
               rocks::Rotator<double>(showcase_layout::CameraPitchDegrees, 0.0, 0.0),
               rocks::Vec3d::One()));
    }

    const rocks::StringView wanted(focus);
    for (rocks::uint32 row = 0; row < ShowcaseRows; ++row) {
        for (rocks::uint32 column = 0; column < ShowcaseColumns; ++column) {
            if (LastPathSegment(MaterialShowcaseExhibits[row][column].material) != wanted) {
                continue;
            }

            const double height =
                RowBase(row) + showcase_layout::SphereCenterHeight + FocusHeight;
            return rocks::Result<rocks::Transform>::Success(
                At(rocks::Vec3d(RowX(row) - FocusDistance, ColumnY(column), height),
                   rocks::Rotator<double>(FocusPitchDegrees, 0.0, 0.0), rocks::Vec3d::One()));
        }
    }

    rocks::Log::Error(LogMaterialShowcase,
                      "--showcase-focus {Name} is not a showcase exhibit; give a material name "
                      "from the exhibit table such as MI_WaterClear",
                      wanted);
    return rocks::Result<rocks::Transform>::Failure(rocks::ErrorCode::NotFound);
}

// 자동 투어 카메라를 스폰한다(20.12절 — T 키로 켤 수 있게 늘 둔다). startActive면 시작부터 켠다.
rocks::Result<void> SpawnTourCamera(rocks::World& world, bool startActive) noexcept {
    auto tour = world.SpawnActorDeferred<MaterialShowcaseTourCamera>();
    if (!tour) {
        return rocks::Result<void>::Failure(tour.Error());
    }

    (void)world.With<MaterialShowcaseTourCamera>(
        tour.Value(), [startActive](MaterialShowcaseTourCamera& camera) noexcept {
            camera.SetStartActive(startActive);
        });
    if (auto finished = world.FinishSpawning(tour.Value()); !finished) {
        return finished;
    }

    rocks::Log::Info(LogMaterialShowcase,
                     "Material showcase tour: {Seconds} s loop, {State} (T toggles; starting on "
                     "plays the {Intro} s tunnel intro first)",
                     MaterialShowcaseTourSeconds(), startActive ? "on" : "off",
                     MaterialShowcaseTourIntroSeconds());
    return rocks::Result<void>::Success();
}

// 도입 터널(20.14절)을 SM_Cube 상자 다섯(바닥 판·양 벽·천장·안쪽 끝 막음)으로 짓는다. 출구(+X
// 끝)만 열려 해가 안쪽 끝으로 새 들지 않는다.
rocks::Result<void> SpawnTunnel(rocks::World& world, const rocks::AssetLoader& loader) noexcept {
    const rocks::AssetId cube = FindAsset(loader, PlatformMeshPath);
    const rocks::AssetId material = FindAsset(loader, TunnelMaterialPath);
    const double wall = showcase_layout::TunnelWallThickness;
    const double length = showcase_layout::TunnelLength;
    const double width = showcase_layout::TunnelWidth;
    const double height = showcase_layout::TunnelHeight;
    const double centerX = showcase_layout::TunnelExitX - length * 0.5;
    const double outerWidth = width + 2.0 * wall;
    const double floorThickness = showcase_layout::TunnelFloorThickness;
    struct Box {
        rocks::Vec3d center;
        rocks::Vec3d size;
    };

    const Box boxes[] = {
        {rocks::Vec3d(centerX, 0.0, floorThickness * 0.5),
         rocks::Vec3d(length, width, floorThickness)},
        {rocks::Vec3d(centerX, -(width + wall) * 0.5, (height + wall) * 0.5),
         rocks::Vec3d(length, wall, height + wall)},
        {rocks::Vec3d(centerX, (width + wall) * 0.5, (height + wall) * 0.5),
         rocks::Vec3d(length, wall, height + wall)},
        {rocks::Vec3d(centerX, 0.0, height + wall * 0.5), rocks::Vec3d(length, outerWidth, wall)},
        {rocks::Vec3d(showcase_layout::TunnelInnerEndX - wall * 0.5, 0.0, (height + wall) * 0.5),
         rocks::Vec3d(wall, outerWidth, height + wall)},
    };
    for (const Box& box : boxes) {
        const rocks::Transform at =
            At(box.center, rocks::Rotator<double>(), box.size * (1.0 / CubeSize));
        if (auto spawned = SpawnIfFound(world, cube, at, material); !spawned) {
            return spawned;
        }
    }

    return rocks::Result<void>::Success();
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
    const rocks::Vec3d center(showcase_layout::TunnelExitX - length * 0.5, 0.0,
                              showcase_layout::TunnelHeight * 0.5);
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

rocks::Result<void> SpawnExhibits(rocks::World& world, const rocks::AssetLoader& loader) noexcept {
    const rocks::AssetId sphere = FindAsset(loader, SpherePath);
    const rocks::AssetId pedestal = FindAsset(loader, PedestalPath);
    const rocks::AssetId plaque = FindAsset(loader, PlaquePath);
    const rocks::AssetId pedestalMaterial = FindAsset(loader, PedestalMaterialPath);
    const rocks::AssetId platform = FindAsset(loader, PlatformMeshPath);
    const rocks::AssetId floorMaterial = FindAsset(loader, FloorMaterialPath);
    const rocks::Vec3d one = rocks::Vec3d::One();
    for (rocks::uint32 row = 0; row < ShowcaseRows; ++row) {
        const double x = RowX(row);
        const double base = RowBase(row);
        // 뒷줄은 바닥에서 올라온 단 위에 선다.
        if (row > 0) {
            const rocks::Transform step =
                At(rocks::Vec3d(x, 0.0, base * 0.5), rocks::Rotator<double>(),
                   rocks::Vec3d(RowSpacing / CubeSize, PlatformWidth / CubeSize, base / CubeSize));
            if (auto spawned = SpawnIfFound(world, platform, step, floorMaterial); !spawned) {
                return spawned;
            }
        }

        for (rocks::uint32 column = 0; column < ShowcaseColumns; ++column) {
            const MaterialShowcaseExhibit& exhibit = MaterialShowcaseExhibits[row][column];
            const double y = ColumnY(column);
            const rocks::Transform stand =
                At(rocks::Vec3d(x, y, base), rocks::Rotator<double>(), one);
            if (auto spawned = SpawnIfFound(world, pedestal, stand, pedestalMaterial); !spawned) {
                return spawned;
            }

            const rocks::Transform ball =
                At(rocks::Vec3d(x, y, base + PedestalHeight + SphereRadius),
                   rocks::Rotator<double>(0.0, SphereYawDegrees, 0.0), one);
            if (auto spawned =
                    SpawnIfFound(world, sphere, ball, FindAsset(loader, exhibit.material));
                !spawned) {
                return spawned;
            }

            const rocks::Transform label =
                At(rocks::Vec3d(x - PlaqueOffset, y, base + PlaqueHeight),
                   rocks::Rotator<double>(PlaqueTiltDegrees, 0.0, 0.0), one);
            if (auto spawned = SpawnIfFound(world, plaque, label, FindAsset(loader, exhibit.label));
                !spawned) {
                return spawned;
            }
        }

        // 주제마다 반사 capture 하나(컴포넌트 기본 영향 반경)를 줄 앞 트인 공간에 둔다.
        for (rocks::uint32 theme = 0; theme < showcase_layout::ThemesPerRow; ++theme) {
            const rocks::Transform capture =
                At(rocks::Vec3d(x - ReflectionCaptureForward, showcase_layout::ThemeCenterY(theme),
                                base + ReflectionCaptureHeight),
                   rocks::Rotator<double>(), one);
            if (auto spawned = world.SpawnActor<rocks::SphereReflectionCapture>(
                    rocks::SpawnParams::At(capture));
                !spawned) {
                return rocks::Result<void>::Failure(spawned.Error());
            }
        }
    }

    const rocks::Transform floor = At(rocks::Vec3d(RowX(0), 0.0, 0.0), rocks::Rotator<double>(),
                                      rocks::Vec3d(FloorScale, FloorScale, 1.0));
    return SpawnIfFound(world, FindAsset(loader, FloorMeshPath), floor, floorMaterial);
}

} // namespace

rocks::Result<void> PopulateMaterialShowcase(rocks::World& world, bool tour, SandboxSky sky,
                                             const char* focus) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogMaterialShowcase,
                          "The material showcase needs the engine asset manager (cooked content); "
                          "the world has none");
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    auto start = CameraStart(focus);
    if (!start) {
        return rocks::Result<void>::Failure(start.Error());
    }

    if (auto spawned =
            world.SpawnActor<rocks::PlayerStart>(rocks::SpawnParams::At(start.Value()));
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

    rocks::Log::Info(LogMaterialShowcase, "Material showcase: {Rows} rows of {Columns} exhibits",
                     ShowcaseRows, ShowcaseColumns);
    if (auto exhibits = SpawnExhibits(world, manager->Loader()); !exhibits) {
        return exhibits;
    }

    if (auto tunnel = SpawnTunnel(world, manager->Loader()); !tunnel) {
        return tunnel;
    }

    if (auto exposure = SpawnTunnelExposureVolume(world); !exposure) {
        return exposure;
    }

    return SpawnTourCamera(world, tour);
}

} // namespace sandbox
