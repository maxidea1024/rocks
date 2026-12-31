#include "PlumeSpritesShowcase.h"

#include "PlumeSpritesSystems.h"
#include "SandboxSpawn.h"
#include "SandboxTestAssets.h"
#include "TerrainShowcaseSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeSpritesShowcase{"Sandbox.PlumeSprites"};

// 배경 벽 머티리얼이다(Unlit 불투명 상수 — 두 렌더 경로의 조명 차이가 판정 영역에 들어오지 않는다).
constexpr StringView SpritesWallMaterialPath = "/Game/Materials/M_UnlitConstant";
// 노출을 고정한다(자동 노출이 단계마다 화면을 바꾸지 않게 — EV100 0).
constexpr float SpritesExposureEv100 = 0.0f;

// packages에서 path 에셋의 id를 찾는다. 없으면 NotFound와 Error다.
Result<AssetId> SpritesAssetAt(Allocator& allocator, EditorPackageSet& packages,
                               StringView path) noexcept {
    auto logical = ParseLogicalPath(allocator, path);
    if (!logical) {
        return Result<AssetId>::Failure(logical.Error());
    }

    const AssetIndex* index = packages.Index();
    auto entry = index != nullptr ? index->FindByPath(logical.Value())
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        Log::Error(LogPlumeSpritesShowcase, "Plume sprites: {Path} is not in the project", path);
        return Result<AssetId>::Failure(entry.Error());
    }

    return Result<AssetId>::Success(entry.Value()->id);
}

// 효과 하나(Actor + root EffectComponent)를 at에 둔다.
Result<void> SpritesSpawnEffect(Allocator& allocator, World& world,
                                const PlumeSpritesSystem& system, const Transform& at) noexcept {
    auto actor = world.SpawnActorDeferred<Actor>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component = world.AddComponent<EffectComponent>(actor.Value());
    if (!component) {
        (void)world.DestroyActor(actor.Value());
        return Result<void>::Failure(component.Error());
    }

    SoftObjectRef<PlumeSystem> reference(allocator);
    auto set = reference.TryAssign(system.id, StringView());
    if (set) {
        set = world.With<Actor>(actor.Value(), [&component](Actor& value) noexcept {
            return value.SetRootComponent(component.Value());
        });
    }

    if (set) {
        set = world.With<EffectComponent>(component.Value(), [&](EffectComponent& value) noexcept {
            value.autoActivate = system.autoActivate;
            return value.SetSystem(reference);
        });
    }

    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

// at(UE 회전 — yaw 도)에 시점 태그 tag인 카메라 Actor(root CameraComponent, 수평 시야각 90도)를
// 둔다.
Result<void> SpritesSpawnCamera(World& world, const Vec3d& location, double yaw,
                                StringView tag) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto camera = world.AddComponent<CameraComponent>(actor.Value());
    if (!camera) {
        (void)world.DestroyActor(actor.Value());
        return Result<void>::Failure(camera.Error());
    }

    Transform at = Transform::Identity();
    at.translation = location;
    at.rotation = Rotator<double>(0.0, yaw, 0.0).ToQuaternion();
    auto set = world.With<Actor>(actor.Value(), [&camera](Actor& value) noexcept {
        return value.SetRootComponent(camera.Value());
    });
    if (set) {
        set = world.With<CameraComponent>(
            camera.Value(), [&at](CameraComponent& value) noexcept -> Result<void> {
                if (auto placed = value.SetRelativeTransform(at); !placed) {
                    return placed;
                }

                return value.SetFieldOfView(PlumeSpritesCameraFov);
            });
    }

    if (set) {
        auto name = world.Objects().Names()->TryIntern(tag);
        set = name ? world.With<Actor>(
                         actor.Value(),
                         [&name](Actor& value) noexcept { return value.AddTag(name.Value()); })
                   : Result<void>::Failure(name.Error());
    }

    if (!set) {
        (void)world.DestroyActor(actor.Value());
    }

    return set;
}

} // namespace

PlumeSpritesShowcase::PlumeSpritesShowcase(Allocator& allocator, EditorPackageSet& packages,
                                           const char* capturePath) noexcept
    : allocator_(allocator), packages_(packages), check_(allocator, capturePath) {
}

Result<void> PlumeSpritesShowcase::SaveAssets(const AssetDatabaseLock& lock) noexcept {
    return SavePlumeSpritesSystems(allocator_, packages_, lock);
}

Result<void> PlumeSpritesShowcase::Populate(World& world) noexcept {
    // 실행 모드는 `--save-level`이 저장한 시스템 패키지를 읽는다(메모리 조립본은 쿠킹할 수 없다).
    for (const PlumeSpritesSystem& system : PlumeSpritesSystems) {
        AssetDiagnostic failure;
        if (auto opened = packages_.Open(system.id, nullptr, &failure); !opened) {
            Log::Error(LogPlumeSpritesShowcase,
                       "Plume sprites: {Path} is missing; run --save-level first", system.path);
            return Result<void>::Failure(opened.Error());
        }
    }

    Transform eye = Transform::Identity();
    eye.translation = Vec3d(-PlumeSpritesCameraDistance, 0.0, PlumeSpritesCameraZ);
    eye.rotation = Rotator<double>(0.0, 0.0, 0.0).ToQuaternion();
    auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(eye));
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    auto tag = world.Objects().Names()->TryIntern(PlumeSpritesViewTag);
    if (!tag) {
        return Result<void>::Failure(tag.Error());
    }

    if (auto tagged = world.With<Actor>(
            start.Value(), [&tag](Actor& value) noexcept { return value.AddTag(tag.Value()); });
        !tagged) {
        return tagged;
    }

    // vignette를 끈다: 판정이 화면 전체 입자 픽셀(무게중심·비율)을 재므로 가장자리 벽이 어두워져
    // 입자로 세이면 안 된다.
    if (auto exposure = SpawnShowcaseExposure(world, SpritesExposureEv100, 0.0f); !exposure) {
        return exposure;
    }

    auto wallMaterial = SpritesAssetAt(allocator_, packages_, SpritesWallMaterialPath);
    if (!wallMaterial) {
        return Result<void>::Failure(wallMaterial.Error());
    }

    // 두 카메라 뒤에 벽을 하나씩 둔다(어느 카메라에서도 배경이 같은 unlit 단색이다).
    for (const double side : {1.0, -1.0}) {
        Transform wall = Transform::Identity();
        wall.translation = Vec3d(side * PlumeSpritesWallX, 0.0, PlumeSpritesWallZ);
        wall.scale = Vec3d(PlumeSpritesWallScaleX, PlumeSpritesWallScaleY, PlumeSpritesWallScaleZ);
        if (auto spawned = SpawnMesh(world, SandboxCubeMesh, wall, wallMaterial.Value());
            !spawned) {
            return spawned;
        }
    }

    const Vec3d cameraA(-PlumeSpritesCameraDistance, 0.0, PlumeSpritesCameraZ);
    const Vec3d cameraB(PlumeSpritesCameraDistance, 0.0, PlumeSpritesCameraZ);
    if (auto spawned = SpritesSpawnCamera(world, cameraA, 0.0, PlumeSpritesCameraATag); !spawned) {
        return spawned;
    }

    if (auto spawned = SpritesSpawnCamera(world, cameraB, 180.0, PlumeSpritesCameraBTag);
        !spawned) {
        return spawned;
    }

    for (usize index = 0; index < PlumeSpritesSystemCount; ++index) {
        Transform at = Transform::Identity();
        at.translation =
            Vec3d(PlumeSpritesEffectX, PlumeSpritesEffectY[index], PlumeSpritesEffectZ);
        if (auto spawned = SpritesSpawnEffect(allocator_, world, PlumeSpritesSystems[index], at);
            !spawned) {
            Log::Error(LogPlumeSpritesShowcase, "Plume sprites: the effect {Path} was not placed",
                       PlumeSpritesSystems[index].path);
            return spawned;
        }
    }

    Log::Info(LogPlumeSpritesShowcase,
              "Plume sprites showcase: {Count} effects between two walls, two cameras",
              PlumeSpritesSystemCount);
    return Result<void>::Success();
}

bool PlumeSpritesShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    return check_.Update(frame);
}

void PlumeSpritesShowcase::LeaveWorld() noexcept {
    check_.LeaveWorld();
}

bool PlumeSpritesShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    return check_.Finish(renderer);
}

} // namespace sandbox
