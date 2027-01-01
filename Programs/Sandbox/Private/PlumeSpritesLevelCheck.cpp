#include "PlumeSpritesLevelCheck.h"

#include "PlumeSpritesJudge.h"
#include "PngFile.h"
#include "ScreenHost.h"
#include "ScreenRenderer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <PlumeRender/PlumeSceneSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeSpritesCheck{"Sandbox.PlumeSpritesCheck"};

// 준비 프레임 R 뒤 정지 화면까지의 프레임 수다(1/60초 고정 — 2초, Basic 띠가 다 자란다).
constexpr uint64 SpritesCheckStillFrames = 120;
// 많은 입자 단계: 활성 뒤 화면까지의 프레임 수다.
constexpr uint64 SpritesCheckManyFrames = 30;
// 화면 카메라가 목표에 닿은 뒤 남기기까지 기다리는 프레임 수다(시간 누적이 새 카메라로 쌓인다).
constexpr uint32 SpritesCheckSettleFrames = 8;
// 화면 카메라가 목표에 닿았다고 보는 거리(cm)다.
constexpr double SpritesCheckCameraTolerance = 0.5;
// 단계 화면 파일 이름에 붙는 말이다(slot 1–4).
constexpr StringView SpritesCheckShotSuffixes[] = {"", "-opposite", "-move-before", "-move-after",
                                                   "-many"};

Vec3d SpritesCheckCameraALocation() noexcept {
    return Vec3d(-PlumeSpritesCameraDistance, 0.0, PlumeSpritesCameraZ);
}

Vec3d SpritesCheckCameraBLocation() noexcept {
    return Vec3d(PlumeSpritesCameraDistance, 0.0, PlumeSpritesCameraZ);
}

// 이동 단계 step 번째 카메라 A 자리다.
Vec3d SpritesCheckMoveLocation(uint32 step) noexcept {
    return SpritesCheckCameraALocation() +
           Vec3d(0.0,
                 PlumeSpritesMoveDistance * static_cast<double>(step) /
                     static_cast<double>(PlumeSpritesMoveFrames),
                 0.0);
}

// tag를 가진 Actor다(없으면 null). 둘 이상이면 duplicate를 참으로 둔다(고를 수 없다).
ObjectHandle SpritesCheckTaggedActor(World& world, StringView tag, bool& duplicate) noexcept {
    duplicate = false;
    auto name = world.Objects().Names()->TryFind(tag);
    if (!name) {
        return ObjectHandle();
    }

    ObjectHandle found;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto tagged = world.With<Actor>(
            actor, [&name](Actor& value) noexcept { return value.HasTag(name.Value()); });
        if (tagged && tagged.Value()) {
            duplicate |= !found.IsNull();
            found = actor;
        }
    });
    return found;
}

// actor의 root component다(없으면 null).
ObjectHandle SpritesCheckRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle();
}

} // namespace

PlumeSpritesLevelCheck::PlumeSpritesLevelCheck(Allocator& allocator,
                                               const char* capturePath) noexcept
    : allocator_(allocator), capturePath_(capturePath) {
}

bool PlumeSpritesLevelCheck::Fail(const char* what) noexcept {
    Log::Error(LogPlumeSpritesCheck, "The plume-sprites level check failed: {What}",
               StringView(what));
    stage_ = Stage::Failed;
    return true;
}

bool PlumeSpritesLevelCheck::Find(const SourceShowcaseFrame& frame) noexcept {
    World& world = frame.world;
    // 대상 연결(10.20.2절): 클라이언트 게임 World에는 두 subsystem이 있다.
    if (world.GetSubsystem<PlumeWorldSubsystem>() == nullptr) {
        return Fail("the game World has no PlumeWorldSubsystem");
    }

    const PlumeSceneSubsystem* scene = world.GetSubsystem<PlumeSceneSubsystem>();
    if (scene == nullptr) {
        return Fail("the game World has no PlumeSceneSubsystem");
    }

    if (!scene->IsHooked()) {
        return Fail("PlumeSceneSubsystem is not hooked to the World and its render scene");
    }

    // 효과는 Actor마다 root EffectComponent 하나다(10.20.3절 장면 배치). 시스템 AssetId로 고른다.
    bool duplicate = false;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const ObjectHandle root = SpritesCheckRootOf(world, actor);
        if (root.IsNull()) {
            return;
        }

        auto asset = world.With<EffectComponent>(
            root, [](EffectComponent& effect) noexcept { return effect.GetSystem().asset; });
        if (!asset) {
            return;
        }

        for (usize index = 0; index < PlumeSpritesSystemCount; ++index) {
            if (asset.Value() == PlumeSpritesSystems[index].id) {
                duplicate |= !effects_[index].IsNull();
                effects_[index] = root;
            }
        }
    });
    if (duplicate) {
        return Fail("a Plume sprites system is placed more than once");
    }

    for (usize index = 0; index < PlumeSpritesSystemCount; ++index) {
        if (effects_[index].IsNull()) {
            Log::Error(LogPlumeSpritesCheck, "The level has no effect component for {System}",
                       PlumeSpritesSystems[index].path);
            return Fail("an effect of the scene is missing (run --save-level and cook again)");
        }

        if (PlumeSpritesSystems[index].autoActivate) {
            readyBatches_ += PlumeSpritesSystems[index].spriteRenderers;
        }
    }

    bool duplicateA = false;
    bool duplicateB = false;
    cameraA_ = SpritesCheckTaggedActor(world, PlumeSpritesCameraATag, duplicateA);
    cameraB_ = SpritesCheckTaggedActor(world, PlumeSpritesCameraBTag, duplicateB);
    if (duplicateA || duplicateB) {
        return Fail("more than one actor is tagged PlumeCameraA or PlumeCameraB");
    }

    if (cameraA_.IsNull() || cameraB_.IsNull()) {
        return Fail("the level has no camera actors tagged PlumeCameraA and PlumeCameraB");
    }

    cameraAComponent_ = SpritesCheckRootOf(world, cameraA_);
    auto camera = world.With<CameraComponent>(cameraAComponent_,
                                              [](CameraComponent&) noexcept { return true; });
    if (!camera) {
        return Fail("the PlumeCameraA actor has no root CameraComponent");
    }

    stage_ = Stage::Ready;
    entering_ = true;
    waiting_ = "the first player has no controller to look through camera A";
    Log::Info(LogPlumeSpritesCheck,
              "Plume sprites level check: {Count} effects and two cameras found, waiting for "
              "{Batches} sprite batches",
              PlumeSpritesSystemCount, readyBatches_);
    return false;
}

bool PlumeSpritesLevelCheck::IsReady(const SourceShowcaseFrame& frame) noexcept {
    World& world = frame.world;
    for (usize index = 0; index < PlumeSpritesSystemCount; ++index) {
        if (!PlumeSpritesSystems[index].autoActivate) {
            continue;
        }

        auto active = world.With<EffectComponent>(
            effects_[index], [](EffectComponent& effect) noexcept { return effect.IsActive(); });
        if (!active || !active.Value()) {
            waiting_ = "an auto-activate effect is not active";
            return false;
        }
    }

    const PlumeSceneSubsystem* scene = world.GetSubsystem<PlumeSceneSubsystem>();
    if (scene == nullptr || scene->LastBuiltBatchCount() < readyBatches_) {
        waiting_ = "the scene did not build a sprite batch for every renderer";
        return false;
    }

    if (frame.sourceBusy) {
        waiting_ = "the asset source still has cooking to do";
        return false;
    }

    // 벽 메시·머티리얼처럼 입자가 아닌 장면 내용도 다 올라왔어야 한다(비교 판정의 배경).
    if (frame.screen.ContentFrames() == 0) {
        waiting_ = "the scene content (walls) is not ready";
        return false;
    }

    if (!IsSettledAt(frame, SpritesCheckCameraALocation())) {
        waiting_ = "the view did not reach camera A";
        return false;
    }

    return true;
}

bool PlumeSpritesLevelCheck::LookThrough(const SourceShowcaseFrame& frame,
                                         ObjectHandle camera) noexcept {
    if (frame.player.IsNull()) {
        // 첫 LocalPlayer의 controller가 아직 없다. 다음 프레임에 다시 본다.
        return false;
    }

    auto switched = frame.world.With<PlayerController>(
        frame.player, [camera](PlayerController& controller) noexcept {
            controller.SetViewTargetWithBlend(camera);
        });
    if (!switched) {
        Fail("the view target of the first player could not be set");
        return false;
    }

    settled_ = 0;
    return true;
}

bool PlumeSpritesLevelCheck::IsSettledAt(const SourceShowcaseFrame& frame,
                                         const Vec3d& target) noexcept {
    const Vec3d offset = frame.screen.SceneCamera().location - target;
    if (Dot(offset, offset) > SpritesCheckCameraTolerance * SpritesCheckCameraTolerance) {
        settled_ = 0;
        return false;
    }

    ++settled_;
    return settled_ > SpritesCheckSettleFrames;
}

void PlumeSpritesLevelCheck::Capture(const SourceShowcaseFrame& frame, uint32 slot) noexcept {
    // 이 프레임은 바꾼 것이 없어 지난 프레임과 같은 카메라로 그린다(바꾼 것은 다음 tick부터
    // 듣는다).
    frame.screen.SetCaptureSlot(slot);
    cameras_[slot] = frame.screen.SceneCamera();
    captured_[slot] = true;
    Log::Info(LogPlumeSpritesCheck,
              "Plume sprites level check: slot {Slot} at frame {Frame} (camera at ({X}, {Y}, {Z}))",
              slot, frame.number, cameras_[slot].location.x, cameras_[slot].location.y,
              cameras_[slot].location.z);
}

bool PlumeSpritesLevelCheck::MoveCameraA(const SourceShowcaseFrame& frame, uint32 step) noexcept {
    Transform at = Transform::Identity();
    at.translation = SpritesCheckMoveLocation(step);
    at.rotation = Rotator<double>(0.0, 0.0, 0.0).ToQuaternion();
    auto moved = frame.world.With<CameraComponent>(
        cameraAComponent_,
        [&at](CameraComponent& camera) noexcept { return camera.SetRelativeTransform(at); });
    return static_cast<bool>(moved);
}

bool PlumeSpritesLevelCheck::Update(const SourceShowcaseFrame& frame) noexcept {
    // 끝난 뒤 프레임이 남긴 slot을 다시 덮지 않도록 먼저 연습 slot으로 돌린다.
    frame.screen.SetCaptureSlot(ScratchSlot);
    if (stage_ == Stage::Done || stage_ == Stage::Failed) {
        return true;
    }

    if (!captureRequested_) {
        if (auto requested = frame.screen.RequestCapture(); !requested) {
            return Fail("the screen captures could not be requested");
        }

        captureRequested_ = true;
    }

    if (entering_) {
        // 단계에 들어가는 일(카메라 바꾸기·활성)은 앞 단계를 남긴 다음 프레임에 한다. 남긴 프레임은
        // 이미 그 카메라·장면으로 그렸다.
        return Enter(frame);
    }

    switch (stage_) {
    case Stage::Find:
        return Find(frame);
    case Stage::Ready:
        if (IsReady(frame)) {
            readyFrame_ = frame.number;
            stageFrame_ = frame.number;
            stage_ = Stage::Still;
            Log::Info(LogPlumeSpritesCheck, "Plume sprites level check: ready at frame {Frame}",
                      readyFrame_);
        }

        return false;
    case Stage::Still:
        if (frame.number < readyFrame_ + SpritesCheckStillFrames ||
            !IsSettledAt(frame, SpritesCheckCameraALocation())) {
            return false;
        }

        Capture(frame, StillSlot);
        stage_ = Stage::Opposite;
        entering_ = true;
        return false;
    case Stage::Opposite:
        if (!IsSettledAt(frame, SpritesCheckCameraBLocation())) {
            return false;
        }

        Capture(frame, OppositeSlot);
        stage_ = Stage::MoveStart;
        entering_ = true;
        return false;
    case Stage::MoveStart:
        if (!IsSettledAt(frame, SpritesCheckCameraALocation())) {
            return false;
        }

        Capture(frame, MoveBeforeSlot);
        moveStep_ = 0;
        stage_ = Stage::Moving;
        return false;
    case Stage::Moving:
        if (moveStep_ < PlumeSpritesMoveFrames) {
            ++moveStep_;
            if (!MoveCameraA(frame, moveStep_)) {
                return Fail("camera A could not be moved");
            }

            return false;
        }

        if (!IsSettledAt(frame, SpritesCheckMoveLocation(PlumeSpritesMoveFrames))) {
            return false;
        }

        Capture(frame, MoveAfterSlot);
        stage_ = Stage::Many;
        entering_ = true;
        return false;
    case Stage::Many:
        if (!manyBuilt_) {
            // 활성이 데이터 준비를 기다릴 수 있으므로 많은 입자 묶음이 처음 생긴 프레임부터 센다.
            const PlumeSceneSubsystem* scene = frame.world.GetSubsystem<PlumeSceneSubsystem>();
            if (scene == nullptr ||
                scene->LastBuiltBatchCount() <
                    readyBatches_ + PlumeSpritesSystems[PlumeSpritesMany].spriteRenderers) {
                waiting_ = "PS_SpriteMany did not build its sprite batch";
                return false;
            }

            manyBuilt_ = true;
            stageFrame_ = frame.number;
        }

        if (frame.number < stageFrame_ + SpritesCheckManyFrames) {
            return false;
        }

        Capture(frame, ManySlot);
        stage_ = Stage::Done;
        Log::Info(LogPlumeSpritesCheck,
                  "Plume sprites level check: all stages captured by frame {Frame}", frame.number);
        // 남긴 이 프레임이 화면에 넘어간 뒤 끝나도록 다음 프레임에 참을 돌려준다.
        return false;
    case Stage::Done:
    case Stage::Failed:
        break;
    }

    return true;
}

bool PlumeSpritesLevelCheck::Enter(const SourceShowcaseFrame& frame) noexcept {
    switch (stage_) {
    case Stage::Ready:
    case Stage::Opposite:
    case Stage::MoveStart:
        if (!LookThrough(frame, stage_ == Stage::Opposite ? cameraB_ : cameraA_)) {
            // controller가 아직 없으면 다음 프레임에 다시 한다.
            return stage_ == Stage::Failed;
        }

        break;
    case Stage::Many: {
        auto activated = frame.world.With<EffectComponent>(
            effects_[PlumeSpritesMany],
            [](EffectComponent& effect) noexcept { effect.Activate(); });
        if (!activated) {
            return Fail("PS_SpriteMany could not be activated");
        }

        manyBuilt_ = false;
        break;
    }
    case Stage::Find:
    case Stage::Still:
    case Stage::Moving:
    case Stage::Done:
    case Stage::Failed:
        break;
    }

    entering_ = false;
    return false;
}

void PlumeSpritesLevelCheck::LeaveWorld() noexcept {
    for (ObjectHandle& effect : effects_) {
        effect = ObjectHandle();
    }

    cameraA_ = ObjectHandle();
    cameraB_ = ObjectHandle();
    cameraAComponent_ = ObjectHandle();
}

bool PlumeSpritesLevelCheck::WriteShots(const screen::ScreenRenderer& renderer) const noexcept {
    if (capturePath_ == nullptr) {
        return true;
    }

    StringView stem(capturePath_);
    constexpr StringView png = ".png";
    if (stem.EndsWith(png)) {
        stem = stem.SliceBytes(0, stem.ByteCount() - png.ByteCount());
    }

    bool written = true;
    for (uint32 slot = OppositeSlot; slot < ShotCount; ++slot) {
        String path(allocator_);
        if (!path.TryAppend(stem) || !path.TryAppend(SpritesCheckShotSuffixes[slot]) ||
            !path.TryAppend(png)) {
            Log::Error(LogPlumeSpritesCheck, "The plume-sprites shot path could not be made");
            return false;
        }

        const Array<uint8>& pixels = renderer.CapturedPixels(slot);
        if (!WritePngFile(allocator_, path.CStr(), pixels.View(), renderer.CaptureWidth(),
                          renderer.CaptureHeight())) {
            written = false;
            continue;
        }

        Log::Info(LogPlumeSpritesCheck, "Plume sprites shot written: {Path}", path.View());
    }

    return written;
}

bool PlumeSpritesLevelCheck::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (stage_ == Stage::Failed) {
        return false;
    }

    if (stage_ != Stage::Done) {
        static constexpr const char* StageNames[] = {
            "find", "ready", "still", "opposite", "move start", "moving", "many particles"};
        const auto index = static_cast<uint8>(stage_);
        Log::Error(
            LogPlumeSpritesCheck,
            "The plume-sprites level check ended at the {Stage} stage before all captures "
            "(ready frame {Ready}; {Waiting}) — raise --frames or see the errors above",
            StringView(index < sizeof(StageNames) / sizeof(StageNames[0]) ? StageNames[index]
                                                                          : "unknown"),
            readyFrame_,
            StringView(stage_ == Stage::Find || stage_ == Stage::Ready || stage_ == Stage::Many
                           ? waiting_
                           : "stage incomplete"));
        return false;
    }

    // 다섯 장 모두 남았어야 한다(Done은 slot 4를 남긴 뒤라 모두 참이다).
    PlumeSpritesShot shots[ShotCount];
    for (uint32 slot = 0; slot < ShotCount; ++slot) {
        if (!captured_[slot]) {
            Log::Error(LogPlumeSpritesCheck, "The plume-sprites slot {Slot} was not captured",
                       slot);
            return false;
        }

        shots[slot].picture = ShowcasePicture::Of(renderer, slot);
        shots[slot].camera = cameras_[slot];
    }

    bool passed = WriteShots(renderer);
    passed &= JudgePlumeSpritesStill(shots[StillSlot]);
    passed &= JudgePlumeSpritesDepthSort(shots[StillSlot], shots[OppositeSlot]);
    passed &= JudgePlumeSpritesOrderHint(shots[StillSlot], shots[OppositeSlot]);
    passed &= JudgePlumeSpritesMove(shots[MoveBeforeSlot], shots[MoveAfterSlot]);
    passed &= JudgePlumeSpritesMany(shots[ManySlot]);
    if (passed) {
        Log::Info(LogPlumeSpritesCheck,
                  "The plume-sprites level check passed (ready frame {Ready})", readyFrame_);
    }

    return passed;
}

} // namespace sandbox
