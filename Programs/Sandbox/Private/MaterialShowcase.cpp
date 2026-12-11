#include "MaterialShowcase.h"
#include "MaterialShowcaseExhibits.h"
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
#include <World/SceneComponent.generated.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogMaterialShowcase{"Sandbox.Showcase"};

// 전시대 배치다(20.3절). 줄은 카메라에서 멀어지는 +X로, 칸은 +Y로 늘어선다. 단위 cm.
constexpr rocks::uint32 ShowcaseRows = MaterialShowcaseRows;
constexpr rocks::uint32 ShowcaseColumns = MaterialShowcaseColumns;
// 첫 줄 전시대 중심의 X다.
constexpr double FirstRowX = 300.0;
// 줄 사이 거리와 줄마다 올라가는 단 높이다(뒷줄 이름표가 앞줄 구체에 가리지 않게).
constexpr double RowSpacing = 300.0;
constexpr double RowRise = 120.0;
constexpr double ColumnSpacing = 170.0;
// SM_ShowcasePedestal 높이와 SM_ShowcaseSphere 반지름이다(make_showcase.py의 m 값 × 100).
constexpr double PedestalHeight = 30.0;
constexpr double SphereRadius = 50.0;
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
constexpr double PlatformWidth = ShowcaseColumns * ColumnSpacing + 2.0 * PlatformSideMargin;
// 바닥(SM_Plane, 한 변 100 cm)의 배율이다(1 km 정사각형).
constexpr double FloorScale = 1000.0;
// 카메라 시작점(PlayerStart)이다: 앞줄 앞 위에서 여섯 줄이 다 보이게 내려다본다.
constexpr double CameraX = -560.0;
constexpr double CameraZ = 600.0;
constexpr double CameraPitchDegrees = -20.0;
// 반사 capture는 줄마다 하나, 그 줄 구체 중심 높이에 둔다.
constexpr double ReflectionCaptureHeight = PedestalHeight + SphereRadius;
// 해: directional 액터 기본 pitch −46°에 yaw를 더해 카메라 왼쪽 뒤에서 비춘다.
constexpr double SunYawDegrees = 35.0;

// 공용 에셋 경로다(make_showcase.py — TestContent/Content/Showcase, 바닥·단은 TestContent 기본
// 메시).
constexpr const char* SpherePath = "/Game/Showcase/Meshes/SM_ShowcaseSphere";
constexpr const char* PedestalPath = "/Game/Showcase/Meshes/SM_ShowcasePedestal";
constexpr const char* PlaquePath = "/Game/Showcase/Meshes/SM_ShowcasePlaque";
constexpr const char* PedestalMaterialPath = "/Game/Showcase/Materials/MI_Pedestal";
constexpr const char* FloorMaterialPath = "/Game/Showcase/Materials/M_ShowcaseFloor";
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
    return FirstRowX + RowSpacing * row;
}

double RowBase(rocks::uint32 row) noexcept {
    return RowRise * row;
}

double ColumnY(rocks::uint32 column) noexcept {
    return ColumnSpacing * (static_cast<double>(column) - (ShowcaseColumns - 1) * 0.5);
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

        // 줄마다 반사 capture 하나(컴포넌트 기본 영향 반경)를 줄 가운데에 둔다.
        const rocks::Transform capture =
            At(rocks::Vec3d(x, 0.0, base + ReflectionCaptureHeight), rocks::Rotator<double>(), one);
        if (auto spawned =
                world.SpawnActor<rocks::SphereReflectionCapture>(rocks::SpawnParams::At(capture));
            !spawned) {
            return rocks::Result<void>::Failure(spawned.Error());
        }
    }

    const rocks::Transform floor = At(rocks::Vec3d(RowX(0), 0.0, 0.0), rocks::Rotator<double>(),
                                      rocks::Vec3d(FloorScale, FloorScale, 1.0));
    return SpawnIfFound(world, FindAsset(loader, FloorMeshPath), floor, floorMaterial);
}

} // namespace

rocks::Result<void> PopulateMaterialShowcase(rocks::World& world) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogMaterialShowcase,
                          "The material showcase needs the engine asset manager (cooked content); "
                          "the world has none");
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    const rocks::Transform start =
        At(rocks::Vec3d(CameraX, 0.0, CameraZ),
           rocks::Rotator<double>(CameraPitchDegrees, 0.0, 0.0), rocks::Vec3d::One());
    if (auto spawned = world.SpawnActor<rocks::PlayerStart>(rocks::SpawnParams::At(start));
        !spawned) {
        return rocks::Result<void>::Failure(spawned.Error());
    }

    if (auto environment = SpawnSkyEnvironment(world); !environment) {
        return environment;
    }

    if (auto sun = SpawnLight<rocks::DirectionalLight>(
            world, rocks::Vec3d(0.0, 0.0, 500.0), rocks::Rotator<double>(0.0, SunYawDegrees, 0.0));
        !sun) {
        return sun;
    }

    rocks::Log::Info(LogMaterialShowcase, "Material showcase: {Rows} rows of {Columns} exhibits",
                     ShowcaseRows, ShowcaseColumns);
    return SpawnExhibits(world, manager->Loader());
}

} // namespace sandbox
