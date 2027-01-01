#include "PlumeFireShowcase.h"

#include "PlumeFireScene.h"
#include "PlumeSpritesSystems.h"
#include "PngFile.h"
#include "SandboxSpawn.h"
#include "SandboxTestAssets.h"
#include "ScreenHost.h"
#include "ScreenRenderer.h"
#include "ShowcasePicture.h"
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
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeRender/PlumeSceneSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeFireShowcase{"Sandbox.PlumeFire"};

// 노출을 고정한다(자동 노출이 가산 불꽃 밝기에 따라 흔들리지 않게 — EV100 0).
constexpr float FireExposureEv100 = 0.0f;
// 불이 준비된 뒤 첫 화면까지 기다리는 프레임(60 프레임/초에서 4초 — 연기가 위까지 찬다)과 화면
// 사이 간격이다.
constexpr uint64 PlumeFireSettleFrames = 240;
constexpr uint64 PlumeFireShotGap = 6;
constexpr uint32 PlumeFireShotCount = 3;
// 화면을 남기지 않는 프레임이 쓰는 자리다(호스트가 slot 0을 `--capture` 경로에 쓴다).
constexpr uint32 PlumeFireScratchSlot = PlumeFireShotCount;

// packages에서 path 에셋의 id를 찾는다. 없으면 NotFound와 Error다.
Result<AssetId> FireAssetAt(Allocator& allocator, EditorPackageSet& packages,
                            StringView path) noexcept {
    auto logical = ParseLogicalPath(allocator, path);
    if (!logical) {
        return Result<AssetId>::Failure(logical.Error());
    }

    const AssetIndex* index = packages.Index();
    auto entry = index != nullptr ? index->FindByPath(logical.Value())
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        Log::Error(LogPlumeFireShowcase, "Plume fire: {Path} is not in the project", path);
        return Result<AssetId>::Failure(entry.Error());
    }

    return Result<AssetId>::Success(entry.Value()->id);
}

// 효과(Actor + root EffectComponent, 자동 활성)를 at에 둔다.
Result<void> FireSpawnEffect(Allocator& allocator, World& world, AssetId system,
                             const Transform& at) noexcept {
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
    auto set = reference.TryAssign(system, StringView());
    if (set) {
        set = world.With<Actor>(actor.Value(), [&component](Actor& value) noexcept {
            return value.SetRootComponent(component.Value());
        });
    }

    if (set) {
        set = world.With<EffectComponent>(component.Value(), [&](EffectComponent& value) noexcept {
            value.autoActivate = true;
            return value.SetSystem(reference);
        });
    }

    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

// 남긴 화면 slot을 `<capturePath>-<slot>.png`에 쓴다.
bool FireWriteShot(Allocator& allocator, const char* capturePath,
                   const screen::ScreenRenderer& renderer, uint32 slot) noexcept {
    const ShowcasePicture picture = ShowcasePicture::Of(renderer, slot);
    if (!picture.IsComplete()) {
        Log::Error(LogPlumeFireShowcase,
                   "Plume fire: screen capture {Slot} is missing (window resized or read failed)",
                   slot);
        return false;
    }

    String path(allocator);
    // slot은 한 자리다(PlumeFireShotCount ≤ 10).
    static_assert(PlumeFireShotCount <= 10);
    const char digit[] = {'-', static_cast<char>('0' + slot)};
    if (!path.TryAppend(StringView(capturePath)) || !path.TryAppend(StringView(digit, 2)) ||
        !path.TryAppend(".png")) {
        Log::Error(LogPlumeFireShowcase, "Plume fire: out of memory while naming shot {Slot}",
                   slot);
        return false;
    }

    if (!WritePngFile(allocator, path.CStr(), picture.pixels, static_cast<uint32>(picture.width),
                      static_cast<uint32>(picture.height))) {
        return false;
    }

    Log::Info(LogPlumeFireShowcase, "Plume fire shot written: {Path}", path.View());
    return true;
}

} // namespace

PlumeFireShowcase::PlumeFireShowcase(Allocator& allocator, EditorPackageSet& packages,
                                     const char* capturePath) noexcept
    : allocator_(allocator), packages_(packages), capturePath_(capturePath) {
}

Result<void> PlumeFireShowcase::SaveAssets(const AssetDatabaseLock& lock) noexcept {
    return SavePlumeFireSystems(allocator_, packages_, lock);
}

Result<void> PlumeFireShowcase::Populate(World& world) noexcept {
    // 실행 모드는 `--save-level`이 저장한 시스템 패키지를 읽는다(메모리 조립본은 쿠킹할 수 없다).
    AssetDiagnostic failure;
    if (auto opened = packages_.Open(PlumeFireSystem.id, nullptr, &failure); !opened) {
        Log::Error(LogPlumeFireShowcase, "Plume fire: {Path} is missing; run --save-level first",
                   PlumeFireSystem.path);
        return Result<void>::Failure(opened.Error());
    }

    Transform eye = Transform::Identity();
    eye.translation = Vec3d(PlumeFireCameraX, 0.0, PlumeFireCameraZ);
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

    if (auto exposure = SpawnShowcaseExposure(world, FireExposureEv100, 0.0f); !exposure) {
        return exposure;
    }

    auto backdrop = FireAssetAt(allocator_, packages_, PlumeFireBackdropMaterialPath);
    if (!backdrop) {
        return Result<void>::Failure(backdrop.Error());
    }

    Transform floor = Transform::Identity();
    floor.translation = Vec3d(0.0, 0.0, PlumeFireFloorZ);
    floor.scale = Vec3d(PlumeFireFloorScaleXY, PlumeFireFloorScaleXY, PlumeFireFloorScaleZ);
    Transform wall = Transform::Identity();
    wall.translation = Vec3d(PlumeFireWallX, 0.0, PlumeFireWallZ);
    wall.scale = Vec3d(PlumeFireWallScaleX, PlumeFireWallScaleY, PlumeFireWallScaleZ);
    for (const Transform& at : {floor, wall}) {
        if (auto spawned = SpawnMesh(world, SandboxCubeMesh, at, backdrop.Value()); !spawned) {
            return spawned;
        }
    }

    Transform fire = Transform::Identity();
    fire.translation = Vec3d(0.0, 0.0, PlumeFireEffectZ);
    if (auto spawned = FireSpawnEffect(allocator_, world, PlumeFireSystem.id, fire); !spawned) {
        Log::Error(LogPlumeFireShowcase, "Plume fire: the effect {Path} was not placed",
                   PlumeFireSystem.path);
        return spawned;
    }

    Log::Info(LogPlumeFireShowcase, "Plume fire showcase: a campfire on a dark floor");
    return Result<void>::Success();
}

bool PlumeFireShowcase::IsReady(const SourceShowcaseFrame& frame) const noexcept {
    const PlumeSceneSubsystem* scene = frame.world.GetSubsystem<PlumeSceneSubsystem>();
    return scene != nullptr && scene->LastBuiltBatchCount() >= PlumeFireSystem.spriteRenderers &&
           !frame.sourceBusy && frame.screen.ContentFrames() != 0;
}

bool PlumeFireShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    if (capturePath_ == nullptr || failed_) {
        return failed_;
    }

    if (!captureRequested_) {
        if (auto requested = frame.screen.RequestCapture(); !requested) {
            Log::Error(LogPlumeFireShowcase, "Plume fire: screen captures were refused ({Error})",
                       ErrorCodeName(requested.Error()));
            failed_ = true;
            return true;
        }

        captureRequested_ = true;
    }

    frame.screen.SetCaptureSlot(PlumeFireScratchSlot);
    if (captured_) {
        captured_ = false;
        ++shots_;
        if (shots_ == PlumeFireShotCount) {
            return true;
        }
    }

    if (readyFrame_ == 0) {
        if (IsReady(frame)) {
            readyFrame_ = frame.number;
            Log::Info(LogPlumeFireShowcase, "Plume fire: ready at frame {Frame}", readyFrame_);
        }

        return false;
    }

    if (frame.number == readyFrame_ + PlumeFireSettleFrames + shots_ * PlumeFireShotGap) {
        frame.screen.SetCaptureSlot(shots_);
        captured_ = true;
    }

    return false;
}

bool PlumeFireShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (capturePath_ == nullptr || failed_) {
        return !failed_;
    }

    if (shots_ != PlumeFireShotCount) {
        Log::Error(LogPlumeFireShowcase, "The run ended after {Shots} of {Count} fire shots",
                   shots_, PlumeFireShotCount);
        return false;
    }

    // 첫 장(slot 0)은 호스트가 `--capture` 경로에 쓴다.
    bool written = true;
    for (uint32 slot = 1; slot < PlumeFireShotCount; ++slot) {
        written &= FireWriteShot(allocator_, capturePath_, renderer, slot);
    }

    return written;
}

} // namespace sandbox
