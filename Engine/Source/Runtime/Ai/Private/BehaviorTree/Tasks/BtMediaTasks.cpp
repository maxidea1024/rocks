#include "../../AiLog.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimePlayAnimation.h"
#include "BtRuntimePlaySound.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlayAnimation.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Object/ObjectRegistry.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// AI4c2 매체 task다(UE BTTask_PlayAnimation·_PlaySound — Docs/Design/AiRuntime 8.21절).
namespace rocks {

namespace {

// controller의 Pawn이다(없으면 null).
ObjectHandle BtMediaPawn(BehaviorTreeComponent& owner) noexcept {
    const ObjectHandle controller = owner.AiOwner();
    if (controller.IsNull() || !owner.HasWorld()) {
        return {};
    }

    auto pawn = owner.GetWorld().With<rocks::Controller>(
        controller, [](rocks::Controller& value) noexcept { return value.PawnHandle(); });
    return pawn ? pawn.Value() : ObjectHandle{};
}

// 사운드 에셋의 재생 스냅숏을 만든다(SoundSource::MakePlayable — 노드 allocator).
Result<SoundSourceRef> BtMakeSoundSnapshot(BtBuildContext& context, ObjectHandle handle) noexcept {
    auto sound = context.Assets().Resolve<SoundSource>(context.Access(), handle);
    if (!sound) {
        return Result<SoundSourceRef>::Failure(sound.Error());
    }

    auto source = sound.Value().Get();
    if (!source) {
        return Result<SoundSourceRef>::Failure(source.Error());
    }

    return source.Value()->MakePlayable(context.NodeAllocator(), context.Assets(),
                                        context.Access());
}

// 애니메이션 참조 글자다(에셋 id, 없으면 None).
Result<void> AppendAnimationText(String& out, const SoftObjectRef<AnimationAsset>& clip) noexcept {
    if (clip.IsNull()) {
        return out.TryAppend("None");
    }

    return value_or_key::AppendFormatted(out, "{}", clip.asset);
}

} // namespace

// --- BtRuntimePlayAnimation ---

BtRuntimePlayAnimation::BtRuntimePlayAnimation(SoftObjectRef<AnimationAsset> clip,
                                               const ValueOrBlackboardKeyBool& looping,
                                               const ValueOrBlackboardKeyBool& nonBlocking,
                                               String description) noexcept
    : clip_(Move(clip)), looping_(looping), nonBlocking_(nonBlocking),
      description_(Move(description)) {
    notifyTick_ = true;
}

BtNodeResult BtRuntimePlayAnimation::ExecuteTask(BehaviorTreeComponent& owner,
                                                 uint8* memory) const noexcept {
    // UE ExecuteTask: 애니메이션·controller·Pawn·mesh가 있어야 한다.
    const ObjectHandle pawn = BtMediaPawn(owner);
    if (clip_.IsNull() || pawn.IsNull()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    const ObjectHandle mesh = world.FindComponent<SkeletalMeshComponent>(pawn);
    if (mesh.IsNull()) {
        return BtNodeResult::Failed;
    }

    const bool looping = looping_.GetValue(owner);
    rocks::AnimationMode previous = rocks::AnimationMode::AnimationBlueprint;
    auto played =
        world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
            previous = component.AnimationMode();
            return component.PlayAnimation(clip_, looping);
        });
    if (!played) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) task ({Node}) could not play the animation "
                     "({Error})",
                     OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(played.Error()));
        return BtNodeResult::Failed;
    }

    if (nonBlocking_.GetValue(owner)) {
        return BtNodeResult::Succeeded;
    }

    Memory& state = BtNodeMemory<Memory>::Get(memory);
    state.mesh = mesh;
    state.elapsed = 0.0;
    state.playLength = platform::PlatformMath::QuietNaN<float>();
    state.previousMode = previous;
    state.looping = looping;
    return BtNodeResult::InProgress;
}

void BtRuntimePlayAnimation::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                                      float deltaSeconds) const noexcept {
    Memory& state = BtNodeMemory<Memory>::Get(memory);
    state.elapsed += deltaSeconds;
    // UE는 시작 때 에셋 길이로 timer를 건다. 클립이 비동기 로드라 로드 뒤에 길이를 읽는다(AID48).
    if (math::IsNaN(state.playLength)) {
        bool pending = false;
        const AnimationClipShared* loaded = nullptr;
        auto read = owner.GetWorld().With<SkeletalMeshComponent>(
            state.mesh, [&](SkeletalMeshComponent& component) noexcept {
                pending = component.IsClipLoadPending();
                loaded = component.LoadedClip();
                return loaded != nullptr ? loaded->playLength : 0.0f;
            });
        if (!read) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) task ({Node}) lost its skeletal mesh ({Error})",
                         OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(read.Error()));
            FinishLatentTask(owner, BtNodeResult::Failed);
            return;
        }

        if (pending) {
            return;
        }

        if (loaded == nullptr) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) task ({Node}) has no loaded animation clip",
                         OwnerTemplate().AssetName(), NodeName());
            CleanUp(owner, state);
            FinishLatentTask(owner, BtNodeResult::Failed);
            return;
        }

        state.playLength = read.Value();
        if (!(state.playLength > 0.0f)) {
            Log::Info(LogBehaviorTree,
                      "{Node}> Instant success due to having a valid AnimationToPlay and "
                      "Character with SkelMesh, but 0-length animation",
                      NodeName());
            FinishLatentTask(owner, BtNodeResult::Succeeded);
            return;
        }
    }

    // UE: loop면 timer가 없다(중단까지).
    if (state.looping || state.elapsed < state.playLength) {
        return;
    }

    CleanUp(owner, state);
    FinishLatentTask(owner, BtNodeResult::Succeeded);
}

BtNodeResult BtRuntimePlayAnimation::AbortTask(BehaviorTreeComponent& owner,
                                               uint8* memory) const noexcept {
    CleanUp(owner, BtNodeMemory<Memory>::Get(memory));
    return BtNodeResult::Aborted;
}

void BtRuntimePlayAnimation::CleanUp(BehaviorTreeComponent& owner,
                                     const Memory& state) const noexcept {
    if (state.previousMode != rocks::AnimationMode::AnimationBlueprint || state.mesh.IsNull() ||
        !owner.HasWorld()) {
        return;
    }

    (void)owner.GetWorld().With<SkeletalMeshComponent>(
        state.mesh, [](SkeletalMeshComponent& component) noexcept {
            component.SetAnimationMode(rocks::AnimationMode::AnimationBlueprint);
        });
}

Result<void> BtRuntimePlayAnimation::StaticDescription(String& out) const noexcept {
    // UE "%s: Anim:'%s' Looping:%s Blocking:%s"(Blocking 글자는 NonBlocking 값 — 8.22절 9).
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

BtTaskPlayAnimation::BtTaskPlayAnimation(Allocator& allocator) noexcept
    : BtTaskNode(allocator), animationToPlay(allocator) {
    (void)nodeName.TryAssign("Play Animation");
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskPlayAnimation::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyBool loop = looping;
    ValueOrBlackboardKeyBool instant = nonBlocking;
    (void)loop.ResolveKey(context, "looping");
    (void)instant.ResolveKey(context, "nonBlocking");
    auto clip = animationToPlay.TryClone(context.NodeAllocator());
    if (!clip) {
        return Created::Failure(clip.Error());
    }

    String description(context.NodeAllocator());
    auto described = description.TryAppend("Anim:'");
    if (described) {
        described = AppendAnimationText(description, animationToPlay);
    }

    if (described) {
        described = description.TryAppend("' Looping:");
    }

    if (described) {
        described = loop.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" NonBlocking:");
    }

    if (described) {
        described = instant.Describe(context, description);
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimePlayAnimation>(Move(clip.Value()), loop, instant,
                                                    Move(description));
}

// --- BtRuntimePlaySound ---

BtRuntimePlaySound::BtRuntimePlaySound(SoundSourceRef sound, String description) noexcept
    : sound_(Move(sound)), description_(Move(description)) {
}

BtNodeResult BtRuntimePlaySound::ExecuteTask(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    (void)memory;
    const ObjectHandle pawn = BtMediaPawn(owner);
    if (!sound_.IsValid() || pawn.IsNull()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    auto root =
        world.With<Actor>(pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    AudioWorldSubsystem* audio = world.GetSubsystem<AudioWorldSubsystem>();
    if (!root || root.Value().IsNull() || audio == nullptr) {
        return BtNodeResult::Failed;
    }

    // UE: SpawnSoundAttached가 null이면(장치 없음 포함) Failed다. 장치 없음은 정상 상태라
    // 로그하지 않는다.
    auto spawned = audio->SpawnSoundAttached(root.Value(), sound_);
    if (!spawned) {
        if (spawned.Error() != ErrorCode::NotReady) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) task ({Node}) could not play the sound ({Error})",
                         OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(spawned.Error()));
        }

        return BtNodeResult::Failed;
    }

    return BtNodeResult::Succeeded;
}

Result<void> BtRuntimePlaySound::StaticDescription(String& out) const noexcept {
    // UE "%s: '%s'".
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": '");
    if (separated) {
        separated = out.TryAppend(description_.View());
    }

    if (separated) {
        separated = out.TryAppend("'");
    }

    return separated;
}

BtTaskPlaySound::BtTaskPlaySound(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("PlaySound");
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskPlaySound::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    const ObjectHandle handle = soundToPlay.Handle();
    String description(context.NodeAllocator());
    SoundSourceRef snapshot;
    if (handle.IsNull()) {
        if (auto none = description.TryAppend("None"); !none) {
            return Created::Failure(none.Error());
        }

        return context.MakeNode<BtRuntimePlaySound>(Move(snapshot), Move(description));
    }

    if (auto named = context.Assets().GetName(context.Access(), handle, description); !named) {
        return Created::Failure(named.Error());
    }

    // 재생 스냅숏을 만든다(UE hard 참조가 BT 에셋과 함께 적재되는 것과 같다 — 실행 노드는
    // Registry를 쥐지 않는다). 노드 allocator는 template 묶음 allocator이고 재생 쪽이 마지막 참조를
    // 다른 스레드에서 놓을 수 있다(엔진·World allocator는 스레드 안전하다).
    auto made = BtMakeSoundSnapshot(context, handle);
    if (made) {
        snapshot = Move(made.Value());
    } else {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Tree}) task ({Node}) can't use sound ({Sound}): {Error}",
                     context.TreeName(), context.NodeName(), description.View(),
                     ErrorCodeName(made.Error()));
    }

    return context.MakeNode<BtRuntimePlaySound>(Move(snapshot), Move(description));
}

} // namespace rocks
