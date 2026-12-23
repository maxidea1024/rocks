#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayBlend.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySettings.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.h>
#include <WorldIntegration/Components/AnimationCompositionPlayOptions.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>
#include <WorldIntegration/Components/AnimationCompositionStatus.h>

#include "SkeletalMeshSlotLayers.h"

namespace rocks {

class RequiredBones;
class SkeletalMeshComponent;
struct AnimationCompositionChange;
struct SkinnedMeshShared;

// SkeletalMeshComponent 하나의 컴포지션 재생이다(Docs/Design/AnimationComposition 6.9절). 에셋
// 항목, 로드를 기다리는 재생, 재생기를 갖고 게임 처리기를 부른다. 컴포넌트가 처음 재생할 때 만들고
// 컴포넌트가 사라질 때까지 둔다. WorldIntegration 비공개 타입이다.
//
// 사용 예(한 프레임):
//   compositions.BeginTick(component, delta);
//   ... // 단일 클립의 진행, pose 평가, 이벤트
//   compositions.EndTick(component);
//
// 컴포넌트를 갖지 않고 부를 때마다 받는다(owner). 조작 함수의 오류는 SkeletalMeshComponent의 같은
// 이름 함수와 같다. 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshAnimationCompositions {
public:
    explicit SkeletalMeshAnimationCompositions(Allocator& allocator) noexcept;
    ~SkeletalMeshAnimationCompositions() noexcept;

    SkeletalMeshAnimationCompositions(const SkeletalMeshAnimationCompositions&) = delete;
    SkeletalMeshAnimationCompositions& operator=(const SkeletalMeshAnimationCompositions&) = delete;

    Result<AnimationCompositionHandle>
    Play(SkeletalMeshComponent& owner, AssetId asset,
         const AnimationCompositionPlayOptions& options) noexcept;
    Result<void> Preload(SkeletalMeshComponent& owner, AssetId asset) noexcept;

    Result<void> Stop(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                      const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept;
    Result<void> StopGroup(SkeletalMeshComponent& owner, Name slotGroup,
                           const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept;
    Result<void> StopAll(SkeletalMeshComponent& owner,
                         const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept;

    Result<void> JumpToSection(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                               Name section) noexcept;
    Result<void> SetNextSection(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                                Name section, Name next) noexcept;
    Result<void> SetPosition(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                             float seconds, bool fireEvents) noexcept;
    Result<void> SetPlayRate(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                             float rate) noexcept;
    Result<void> SetPaused(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                           bool paused) noexcept;

    Optional<AnimationCompositionStatus> Find(AnimationCompositionHandle handle) const noexcept;
    Result<void> CopyLinkOverrides(AnimationCompositionHandle handle,
                                   Array<AnimationCompositionLink>& out) const noexcept;
    AnimationCompositionHandle Active(Name slotGroup) const noexcept;
    // 진행 중인 재생이 하나도 없는지다. 로드를 기다리는 재생은 세지 않는다.
    bool IsIdle() const noexcept {
        return player_.IsIdle();
    }

    // 재생 자료를 항목에 넣고 기다리던 재생을 시작한다. 항목이 없으면 만든다.
    Result<void> ApplyLoaded(SkeletalMeshComponent& owner, AssetId asset,
                             SharedPtr<const AnimationCompositionShared> shared) noexcept;
    // asset을 로드하거나 읽지 못했다. 항목을 버리고 기다리던 재생을 끝낸다.
    void OnLoadFailed(SkeletalMeshComponent& owner, AssetId asset, ErrorCode error) noexcept;

    // 메시 사본이 바뀌었거나 없어졌다. 진행 중인 재생을 끝낸다. 컴포넌트가 아직 반쯤 바뀐
    // 상태라 처리기를 부르지 않는다. 통지는 OnMeshSettled나 Reset이 낸다.
    void OnMeshChanged() noexcept;
    // 메시를 바꾸는 일이 끝났다. 끝난 재생을 알리고, 새 사본이 있으면 기다리던 재생을 시작한다.
    void OnMeshSettled(SkeletalMeshComponent& owner) noexcept;
    // 메시를 로드하지 못했다. 기다리던 재생을 모두 끝낸다.
    void OnMeshLoadFailed(SkeletalMeshComponent& owner) noexcept;
    // 진행 중인 재생을 모두 끝내고 기다리던 재생을 취소한다(다른 메시, 등록 해제). 처리기 안에서
    // 불러도 통지를 모두 내고 돌아온다. 그 통지의 처리기가 새로 요청한 재생은 남는다. silent면
    // 처리기를 부르지 않는다(World 철거).
    void Reset(SkeletalMeshComponent& owner, bool silent) noexcept;
    // 모든 항목을 놓는다(등록 해제). Reset 뒤에 부른다.
    void ReleaseEntries(SkeletalMeshComponent& owner) noexcept;

    // 시간을 delta(초, 0 이상)만큼 진행하고 즉시 이벤트를 부른다. EndTick까지는 조작 함수가 만든
    // 이벤트와 통지를 바로 내지 않고 EndTick이 낸다.
    void BeginTick(SkeletalMeshComponent& owner, double delta) noexcept;
    // 이번 프레임의 이벤트와 통지를 부른다. BeginTick을 부르지 않았으면 아무것도 하지 않는다.
    void EndTick(SkeletalMeshComponent& owner) noexcept;

    // 진행 중인 재생을 슬롯 레이어 순서로 local과 curves에 덮는다(7.2절). 할당에 실패하면 Warning을
    // 내고 끝난 레이어까지의 결과를 둔다.
    //
    // 계약: mesh는 지금 메시 사본이고 local의 길이는 그 본 수다.
    void EvaluateLayers(SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
                        const RequiredBones& required, Span<Transform3f> local,
                        CurveSet& curves) noexcept;
    // 컴포넌트의 slotLayers가 바뀌었다.
    void OnSlotLayersChanged() noexcept;

private:
    // 에셋 하나다. 번호가 로드 slot의 차례다.
    struct Entry {
        // 비어 있으면 빈 자리다.
        AssetId asset;
        // 마지막으로 쓴 차례다(놓을 것을 고른다).
        uint64 lastUse = 0;
        // 로드를 기다리는 동안 비어 있다.
        SharedPtr<const AnimationCompositionShared> data;
        // 지금 메시와의 연결이다. 처음 시작할 때 만들고 메시가 바뀌면 비운다.
        SharedPtr<const AnimationCompositionBinding> binding;
        // 레이어가 없는 슬롯을 쓰는지 살펴봤다(Warning은 한 번만 낸다).
        bool hasCheckedSlots = false;
    };

    // 새 항목을 넣을 빈 자리와, 가득 찼을 때 대신 놓을 항목이다.
    struct EntryPlace {
        uint32 slot = 0;
        Optional<uint32> evicted;
    };

    // 기다리는 재생을 시작하지 않게 하는 조건이다. 그룹을 알기 전에 온 정지와 나중 재생을 적는다.
    struct GroupCancel {
        Name slotGroup;
        AnimationCompositionNotStartedReason reason = AnimationCompositionNotStartedReason::None;
    };

    // 로드를 기다리는 재생이다. 요청한 순서로 둔다.
    struct Waiting {
        explicit Waiting(Allocator& allocator) noexcept : links(allocator), cancels(allocator) {
        }

        AnimationCompositionHandle handle;
        AssetId asset;
        // resume->linkOverrides는 비워 두고 시작할 때 links로 채운다.
        AnimationCompositionPlaySettings settings;
        Array<AnimationCompositionLink> links;
        bool paused = false;
        Array<GroupCancel> cancels;
        // root motion이 있는 나중 재생이 시작했다. root motion이 있는 재생은 하나만 활성이다.
        bool isMotionReplaced = false;
        // None이 아니면 이 이유로 곧 끝낸다.
        AnimationCompositionNotStartedReason cancelled = AnimationCompositionNotStartedReason::None;
    };

    // 로드 통지 함수다(EngineRuntime 33.4절).
    static void OnReady(const ComponentAssetReady& ready) noexcept;

    Entry* FindEntry(AssetId asset) noexcept;
    const Entry* FindEntry(AssetId asset) const noexcept;
    const Waiting* FindWaiting(AnimationCompositionHandle handle) const noexcept;
    Waiting* FindWaiting(AnimationCompositionHandle handle) noexcept;
    bool IsAwaited(AssetId asset) const noexcept;
    // 새 항목의 자리를 찾는다. 아무것도 놓지 않는다. 오류: 항목이 모두 기다리는 중이면
    // CapacityExceeded, 할당 실패.
    Result<EntryPlace> FindPlace() noexcept;
    // 자리에 항목을 넣고 밀려난 항목을 놓는다.
    Entry& PutEntry(SkeletalMeshComponent& owner, const EntryPlace& place, AssetId asset,
                    SharedPtr<const AnimationCompositionShared> data) noexcept;
    void ReleaseEntry(SkeletalMeshComponent& owner, Entry& entry) noexcept;
    // asset의 항목이다. 없으면 상주한 에셋은 바로 읽고, 아니면 로드를 요청한다.
    Result<Entry*> Acquire(SkeletalMeshComponent& owner, AssetId asset) noexcept;
    // entry와 지금 메시의 연결이 있게 한다. 스켈레톤이 다르면 TypeMismatch다.
    Result<void> EnsureBinding(SkeletalMeshComponent& owner, Entry& entry) noexcept;
    // entry가 레이어 없는 슬롯을 쓰면 Warning을 낸다. 메시가 있을 때 부른다.
    void CheckSlots(SkeletalMeshComponent& owner, Entry& entry) noexcept;

    Result<AnimationCompositionPlayBlend>
    ResolveBlend(SkeletalMeshComponent& owner,
                 const AnimationCompositionBlendOverride& blend) noexcept;
    Result<Optional<AnimationCompositionPlayBlend>>
    ResolveBlend(SkeletalMeshComponent& owner,
                 const Optional<AnimationCompositionBlendOverride>& blend) noexcept;
    Result<AnimationCompositionPlaySettings>
    ResolveSettings(SkeletalMeshComponent& owner,
                    const AnimationCompositionPlayOptions& options) noexcept;

    // 재생을 시작하고 Started를 낸다. 실패하면 아무것도 바뀌지 않는다.
    Result<void> Start(SkeletalMeshComponent& owner, Entry& entry,
                       AnimationCompositionHandle handle,
                       const AnimationCompositionPlaySettings& settings, bool paused) noexcept;
    Result<void> Enqueue(AnimationCompositionHandle handle, AssetId asset,
                         const AnimationCompositionPlaySettings& settings) noexcept;
    // 시작할 수 있게 된 재생을 요청한 순서로 모두 시작한다.
    void StartReady(SkeletalMeshComponent& owner) noexcept;
    void StartWaiting(SkeletalMeshComponent& owner, Waiting& waiting) noexcept;
    // slotGroup에 적힌 취소의 이유다. 없으면 None이다.
    static AnimationCompositionNotStartedReason FindGroupCancel(const Waiting& waiting,
                                                                Name slotGroup) noexcept;
    // waiting이 정지됐거나 나중 재생으로 바뀌었는지다. 아니면 None이다.
    AnimationCompositionNotStartedReason
    CancelReason(const Waiting& waiting, const AnimationCompositionShared& data) const noexcept;
    // cancelled를 표시한 재생을 하나씩 빼며 NotStarted를 낸다.
    void FlushCancelled(SkeletalMeshComponent& owner) noexcept;
    void CancelAll(SkeletalMeshComponent& owner,
                   AnimationCompositionNotStartedReason reason) noexcept;

    // 쌓인 이벤트와 통지를 모두 낸다. 이미 내는 중이면 바깥이 이어서 낸다.
    void Drain(SkeletalMeshComponent& owner) noexcept;
    void DrainNow(SkeletalMeshComponent& owner) noexcept;
    // 처리기를 부를 수 있는지다. 컴포넌트가 파괴를 기다리면 isFinal인 것만 부른다.
    bool CanCall(SkeletalMeshComponent& owner, bool isFinal) const noexcept;
    void Fire(SkeletalMeshComponent& owner, const AnimationCompositionEvent& event) noexcept;
    void Notify(SkeletalMeshComponent& owner, const AnimationCompositionChange& change) noexcept;
    void Notify(SkeletalMeshComponent& owner, const AnimationCompositionNotice& notice) noexcept;
    void NotifyNotStarted(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                          AssetId asset, AnimationCompositionNotStartedReason reason) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    Array<Waiting> waiting_;
    AnimationCompositionPlayer player_;
    SkeletalMeshSlotLayers slotLayers_;
    RandomStream random_;
    uint64 useCounter_ = 0;
    bool inTick_ = false;
    bool draining_ = false;
    bool silent_ = false;
    // Ended를 냈고 allAnimationCompositionsEnded를 아직 판단하지 않았다.
    bool endedSeen_ = false;
};

} // namespace rocks
