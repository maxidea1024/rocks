#include "PlumeSpritesShowcase.h"

#include "PlumeSpritesSystems.h"
#include "SandboxSpawn.h"
#include "SandboxTestAssets.h"
#include "TerrainShowcaseSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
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
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeSpritesShowcase{"Sandbox.PlumeSprites"};

// 저장한 레벨을 여는 게임이 고르는 시점 태그다(`--view-tag`).
constexpr StringView SpritesViewTag = "PlumeView";
// 배경 벽 머티리얼이다(Unlit 불투명 상수 — 두 렌더 경로의 조명 차이가 판정 영역에 들어오지 않는다).
constexpr StringView SpritesWallMaterialPath = "/Game/Materials/M_UnlitConstant";

// 카메라(PlayerStart)는 −X에서 +X를 본다(UE 좌표 — X 앞, Z 위, cm).
constexpr double SpritesEyeX = -700.0;
constexpr double SpritesEyeZ = 150.0;
// 벽은 효과 뒤 +X에 선 얇은 상자다(SM_Cube 한 변 100 cm × 배율).
constexpr double SpritesWallX = 500.0;
constexpr double SpritesWallZ = 150.0;
constexpr double SpritesWallScaleX = 0.1;
constexpr double SpritesWallScaleY = 20.0;
constexpr double SpritesWallScaleZ = 12.0;
// 효과는 Y 방향으로 나란히 둔다(PlumeSpritesSystems 차례).
constexpr double SpritesEffectZ = 100.0;
constexpr double SpritesEffectY[] = {-450.0, -150.0, 150.0, 450.0};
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

} // namespace

PlumeSpritesShowcase::PlumeSpritesShowcase(Allocator& allocator,
                                           EditorPackageSet& packages) noexcept
    : allocator_(allocator), packages_(packages) {
}

Result<void> PlumeSpritesShowcase::SaveAssets(const AssetDatabaseLock& lock) noexcept {
    return SavePlumeSpritesSystems(allocator_, packages_, lock);
}

Result<void> PlumeSpritesShowcase::Populate(World& world) noexcept {
    // 실행 모드는 `--save-level`이 저장한 시스템 패키지를 읽는다(메모리 조립본은 쿠킹할 수 없다).
    const Span<const PlumeSpritesSystem> systems = PlumeSpritesSystems();
    for (const PlumeSpritesSystem& system : systems) {
        AssetDiagnostic failure;
        if (auto opened = packages_.Open(system.id, nullptr, &failure); !opened) {
            Log::Error(LogPlumeSpritesShowcase,
                       "Plume sprites: {Path} is missing; run --save-level first", system.path);
            return Result<void>::Failure(opened.Error());
        }
    }

    Transform eye = Transform::Identity();
    eye.translation = Vec3d(SpritesEyeX, 0.0, SpritesEyeZ);
    eye.rotation = Rotator<double>(0.0, 0.0, 0.0).ToQuaternion();
    auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(eye));
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    auto tag = world.Objects().Names()->TryIntern(SpritesViewTag);
    if (!tag) {
        return Result<void>::Failure(tag.Error());
    }

    if (auto tagged = world.With<Actor>(
            start.Value(), [&tag](Actor& value) noexcept { return value.AddTag(tag.Value()); });
        !tagged) {
        return tagged;
    }

    if (auto exposure = SpawnShowcaseExposure(world, SpritesExposureEv100); !exposure) {
        return exposure;
    }

    auto wallMaterial = SpritesAssetAt(allocator_, packages_, SpritesWallMaterialPath);
    if (!wallMaterial) {
        return Result<void>::Failure(wallMaterial.Error());
    }

    Transform wall = Transform::Identity();
    wall.translation = Vec3d(SpritesWallX, 0.0, SpritesWallZ);
    wall.scale = Vec3d(SpritesWallScaleX, SpritesWallScaleY, SpritesWallScaleZ);
    if (auto spawned = SpawnMesh(world, SandboxCubeMesh, wall, wallMaterial.Value()); !spawned) {
        return spawned;
    }

    static_assert(sizeof(SpritesEffectY) / sizeof(SpritesEffectY[0]) == 4);
    if (systems.Size() != sizeof(SpritesEffectY) / sizeof(SpritesEffectY[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < systems.Size(); ++index) {
        Transform at = Transform::Identity();
        at.translation = Vec3d(0.0, SpritesEffectY[index], SpritesEffectZ);
        if (auto spawned = SpritesSpawnEffect(allocator_, world, systems[index], at); !spawned) {
            Log::Error(LogPlumeSpritesShowcase, "Plume sprites: the effect {Path} was not placed",
                       systems[index].path);
            return spawned;
        }
    }

    Log::Info(LogPlumeSpritesShowcase, "Plume sprites showcase: {Count} effects before a wall",
              systems.Size());
    return Result<void>::Success();
}

bool PlumeSpritesShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    // 단계 구동·캡처·판정은 레벨 검사(PU6e3)가 한다. 그때까지 창을 열어 둔다.
    (void)frame;
    return false;
}

bool PlumeSpritesShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    (void)renderer;
    return true;
}

} // namespace sandbox
