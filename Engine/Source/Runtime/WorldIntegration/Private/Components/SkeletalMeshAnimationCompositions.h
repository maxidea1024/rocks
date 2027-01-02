#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationGraph/AnimationGraphSlotShare.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayBlend.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySettings.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionScope.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <AnimationRuntime/Composition/AnimationSlotClipSettings.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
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
#include <WorldIntegration/Components/AnimationSlotClipShared.h>
#include <WorldIntegration/Components/ClipInSlotOptions.h>

#include "SkeletalMeshSlotLayers.h"

namespace rocks {

class AnimationAttributeBlendModeTable;
class PoseChannels;
class RequiredBones;
class RootMotionAccumulator;
class SkeletalMeshComponent;
struct AnimationCompositionChange;
struct SkinnedMeshShared;

// SkeletalMeshComponent 하나의 컴포지션 재생이다(Docs/Design/AnimationComposition 6.9절). 에셋
// 항목, 로드를 기다리는 재생, 재생기를 갖고 게임 처리기를 부른다. 컴포넌트가 처음 재생할 때 만들고
// 컴포넌트가 사라질 때까지 둔다. WorldIntegration 비공개 타입이다.
//
// 사용 예(한 프레임):
//   compositions.Advance(component, delta, AnimationCompositionRootMotionScope::ActiveOnly);
//   ... // 단일 클립의 진행, pose 평가, 이벤트
//   compositions.SendEvents(component);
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
    // 클립 하나를 slot에 재생한다(6.10절).
    Result<AnimationCompositionHandle> PlayClip(SkeletalMeshComponent& owner, AssetId clip,
                                                Name slot,
                                                const ClipInSlotOptions& options) noexcept;
    Result<void> PreloadClip(SkeletalMeshComponent& owner, AssetId clip) noexcept;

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

    // leaderMesh의 재생 leader가 지나가는 구간을 handle이 그대로 지나가게 한다(6.12절).
    Result<void> Follow(SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
                        ObjectHandle leaderMesh, AnimationCompositionHandle leader) noexcept;
    Result<void> StopFollowing(SkeletalMeshComponent& owner,
                               AnimationCompositionHandle handle) noexcept;

    Optional<AnimationCompositionStatus> Find(AnimationCompositionHandle handle) const noexcept;
    Result<void> CopyLinkOverrides(AnimationCompositionHandle handle,
                                   Array<AnimationCompositionLink>& out) const noexcept;
    AnimationCompositionHandle Active(Name slotGroup) const noexcept;
    // 로드한 컴포지션의 자료다. 오류: 로드하는 중 NotReady, 항목이 없음 NotFound, 클립의 항목
    // TypeMismatch.
    Result<SharedPtr<const AnimationCompositionShared>> Loaded(AssetId asset) const noexcept;
    // 끝나지 않은 재생을 시작한 순서로, 이어서 로드를 기다리는 재생을 요청한 순서로 out에 담는다.
    // out은 시작할 때 비운다. 오류: 할당 실패.
    Result<void> CollectHandles(Array<AnimationCompositionHandle>& out) const noexcept;
    // 진행 중인 재생이 하나도 없는지다. 로드를 기다리는 재생은 세지 않는다.
    bool IsIdle() const noexcept {
        return player_.IsIdle();
    }

    // 재생 자료를 항목에 넣고 기다리던 재생을 시작한다. 항목이 없으면 만든다. 같은 에셋을 다른
    // 종류로 쓰고 있으면 TypeMismatch다.
    Result<void> ApplyLoaded(SkeletalMeshComponent& owner, AssetId asset,
                             SharedPtr<const AnimationCompositionShared> shared) noexcept;
    Result<void> ApplyLoadedClip(SkeletalMeshComponent& owner, AssetId clip,
                                 SharedPtr<const AnimationSlotClipShared> shared) noexcept;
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

    // 시간을 delta(초, 0 이상)만큼 진행하고 즉시 이벤트를 부른다. scope의 root motion을 모은다.
    // 앞서 내지 않은 이벤트와 통지가 있으면 먼저 낸다. 할당하지 못해 시간이 흐르지 않았으면
    // 거짓이다. 그때 움직임은 앞 진행의 것이므로 쓰지 않는다.
    bool Advance(SkeletalMeshComponent& owner, double delta,
                 AnimationCompositionRootMotionScope scope) noexcept;
    // 컴포넌트가 Tick했지만 Advance를 부르지 않았다. 그동안 leader가 지나간 구간을 버린다.
    void SkipFollowedTime(SkeletalMeshComponent& owner) noexcept;
    // pose를 계산하기 바로 전에 부른다. 이 뒤에 옮긴 것은 다음 프레임에 다른 메시가 따른다.
    void SealPaths() noexcept {
        player_.SealPaths();
    }

    // 쌓인 이벤트와 통지를 부른다.
    void SendEvents(SkeletalMeshComponent& owner) noexcept;
    // 참인 동안에는 조작 함수가 만든 이벤트와 통지를 바로 내지 않는다. 컴포넌트의 Tick이 시간
    // 진행부터 이벤트까지를 한 묶음으로 할 때 켠다.
    void SetEventsHeld(bool held) noexcept {
        eventsHeld_ = held;
    }

    // 이벤트나 통지의 처리기를 부르는 중인지다.
    bool IsSendingEvents() const noexcept {
        return draining_;
    }

    // root motion이 있는 재생이 있는지다. 블렌드 아웃 중인 것도 센다.
    bool HasRootMotion() const noexcept {
        return player_.HasRootMotion();
    }

    // root motion이 있는 활성 재생이 있는지다.
    bool HasActiveRootMotion() const noexcept {
        return player_.HasActiveRootMotion();
    }

    // 마지막 Advance의 움직임을 재생을 시작한 순서로 이어 붙인다. 가중은 곱하지 않는다.
    Optional<Transform3f> CombinedRootMotion() const noexcept {
        return player_.CombinedRootMotion();
    }

    // 마지막 Advance에서 움직임을 낸 재생을 out 뒤에 더한다(8.6절). 아래 함수들과
    // CombinedRootMotion 앞에 부른다.
    void CollectRootMotionSources(AnimationCompositionRootMotionSourceList& out) noexcept {
        player_.CollectRootMotionSources(out);
    }

    // 마지막 Advance의 움직임을 화면에 보이는 비율로 motion에 섞고, 단일 클립에 남은 비율(0–1)을
    // 돌려준다(8.3절). 오류: 할당 실패. 그때 motion은 정하지 않는다.
    //
    // 계약: mesh는 지금 메시 사본이다.
    Result<float> BlendRootMotion(const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
                                  RootMotionAccumulator& motion) noexcept;

    // EvaluateLayers를 준비하고, 재생이 바탕을 모두 가려 바탕을 계산하지 않아도 되는지 돌려준다.
    // 참이면 부르는 쪽이 channels를 비우고 EvaluateLayers를 부른다. 오류: 할당 실패.
    //
    // 계약: mesh는 지금 메시 사본이다.
    Result<bool> PrepareLayers(const SkeletalMeshComponent& owner,
                               const SkinnedMeshShared& mesh) noexcept;
    // 진행 중인 재생을 슬롯 레이어 순서로 local과 channels에 덮는다(7.2절). attributeModes는 속성을
    // 섞는 방식이고 nullptr이면 모두 Blend다. 오류: 할당 실패. 그때 local과 channels는 끝난
    // 레이어까지의 결과다. PrepareLayers가 참이었으면 정해지지 않으므로 부르는 쪽이 바탕을
    // 계산한다.
    //
    // 계약: 바로 앞에서 PrepareLayers가 성공했다. mesh는 지금 메시 사본이고 local의 길이는 그 본
    // 수다.
    Result<void> EvaluateLayers(const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
                                const RequiredBones& required,
                                const AnimationAttributeBlendModeTable* attributeModes,
                                Span<Transform3f> local, PoseChannels& channels) noexcept;

    // 그래프의 슬롯에 보이는 재생의 마지막 Advance 움직임을 motion에 섞는다. shares는 그래프의
    // 슬롯이 결과에서 차지하는 비율이다(AnimationGraph 15.9절). 오류: 할당 실패. 그때 motion은
    // 정하지 않는다.
    Result<void> AddGraphRootMotion(Span<const AnimationGraphSlotShare> shares,
                                    RootMotionAccumulator& motion) noexcept;

    // 그래프의 Slot 노드가 읽을 재생기다.
    const AnimationCompositionPlayer& Player() const noexcept {
        return player_;
    }

    // 관성 블렌드로 동작을 바꾼 그룹마다의 요청이다(7.4절). 컴포넌트나 그래프가 가져간 뒤 비운다.
    Span<const AnimationCompositionInertialRequest> InertialRequests() const noexcept {
        return player_.InertialRequests();
    }

    void ClearInertialRequests() noexcept {
        player_.ClearInertialRequests();
    }

    // 컴포넌트의 slotLayers가 바뀌었다.
    void OnSlotLayersChanged() noexcept;
    // 그래프가 재생을 시작했다. 진행 중인 재생의 슬롯이 그 그래프에 있는지 본다. 멈췄을 때도
    // 부른다. 그때는 다음 재생이 slotLayers를 본다.
    void OnAnimationGraphChanged(SkeletalMeshComponent& owner) noexcept;
    // 그래프의 레이어를 바꿨다. 보이지 않던 슬롯이 그대로면 다시 알리지 않는다. 계약: 그래프를
    // 재생 중이다.
    void OnAnimationLayersChanged(SkeletalMeshComponent& owner) noexcept;
    // 진행 중인 재생마다 화면에 보일 곳이 없는 슬롯을 알린다. 기다리던 그래프를 재생하지 못하게
    // 됐을 때 부른다. 메시가 없으면 무동작이다.
    void CheckPlayingSlots(SkeletalMeshComponent& owner) noexcept;

private:
    // 컴포지션을 pose에 덮을 레이어다. 미리 보기 슬롯이 있으면 그것 하나다.
    static Span<const AnimationSlotLayer>
    ShownSlotLayers(const SkeletalMeshComponent& owner) noexcept;

    // 항목이 가리키는 에셋의 종류다.
    enum class AssetKind : uint8 {
        Composition,
        SlotClip
    };

    // 에셋에서 읽은 재생 자료다. 종류에 맞는 하나만 있다. 로드를 기다리는 동안 둘 다 비어 있다.
    struct LoadedAsset {
        SharedPtr<const AnimationCompositionShared> composition;
        SharedPtr<const AnimationSlotClipShared> clip;

        explicit operator bool() const noexcept {
            return composition || clip;
        }
    };

    // 에셋 하나다. 번호가 로드 slot의 차례다.
    struct Entry {
        // 비어 있으면 빈 자리다.
        AssetId asset;
        AssetKind kind = AssetKind::Composition;
        // 마지막으로 쓴 차례다(놓을 것을 고른다).
        uint64 lastUse = 0;
        LoadedAsset loaded;
        // 지금 메시와의 연결이다. 처음 시작할 때 만들고 메시가 바뀌면 비운다. 클립만 보고
        // 만들므로 클립 하나를 여러 설정으로 재생해도 같다.
        SharedPtr<const AnimationCompositionBinding> binding;
    };

    // 레이어나 그래프의 노드가 없다고 이미 알린 에셋과 슬롯이다.
    struct MissingLayer {
        AssetId asset;
        Name slot;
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
        // 클립 재생이면 자료를 만드는 설정이다.
        Optional<AnimationSlotClipSettings> clip;
        // 에셋을 로드하기 전에는 비어 있다.
        SharedPtr<const AnimationCompositionData> data;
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

    // 이 컴포넌트의 재생 handle이 leaderMesh의 재생 leader를 따른다.
    struct FollowLink {
        AnimationCompositionHandle handle;
        ObjectHandle leaderMesh;
        AnimationCompositionHandle leader;
    };

    // after가 before보다 나중에 Tick한다.
    struct TimingEdge {
        ObjectHandle after;
        ObjectHandle before;
    };

    // 로드 통지 함수다(EngineRuntime 33.4절).
    static void OnCompositionReady(const ComponentAssetReady& ready) noexcept;
    static void OnClipReady(const ComponentAssetReady& ready) noexcept;
    // 로드한 결과를 컴포넌트에 넣거나 실패를 알린다.
    static void Deliver(const ComponentAssetReady& ready, Result<LoadedAsset> loaded) noexcept;
    static Result<LoadedAsset> ReadLoaded(const ComponentAssetReady& ready,
                                          AssetKind kind) noexcept;
    static const char* KindName(AssetKind kind) noexcept;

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
                    AssetKind kind, LoadedAsset loaded) noexcept;
    void ReleaseEntry(SkeletalMeshComponent& owner, Entry& entry) noexcept;
    // asset의 항목이다. 없으면 상주한 에셋은 바로 읽고, 아니면 로드를 요청한다. 다른 종류로 쓰고
    // 있으면 TypeMismatch다.
    Result<Entry*> Acquire(SkeletalMeshComponent& owner, AssetId asset, AssetKind kind) noexcept;
    Result<void> PreloadEntry(SkeletalMeshComponent& owner, AssetId asset, AssetKind kind) noexcept;
    Result<void> Apply(SkeletalMeshComponent& owner, AssetId asset, AssetKind kind,
                       LoadedAsset loaded) noexcept;
    // 로드한 항목으로 재생 하나의 자료를 만든다. 컴포지션이면 항목의 것이고, 클립이면 clip
    // 설정으로 새로 만든다.
    Result<SharedPtr<const AnimationCompositionData>>
    MakePlayData(const Entry& entry,
                 const Optional<AnimationSlotClipSettings>& clip) const noexcept;
    // entry와 지금 메시의 연결이 있게 한다. data는 entry로 만든 재생 자료다. 스켈레톤이 다르면
    // TypeMismatch다.
    Result<void> EnsureBinding(SkeletalMeshComponent& owner, Entry& entry,
                               const AnimationCompositionData& data) noexcept;
    // data가 화면에 보일 곳이 없는 슬롯을 쓰면 Warning을 낸다. 그래프를 재생하면 그래프의 Slot
    // 노드를, 아니면 slotLayers를 본다. 메시가 있을 때 부른다.
    void CheckSlots(SkeletalMeshComponent& owner, AssetId asset,
                    const AnimationCompositionData& data) noexcept;
    bool HasReportedMissingLayer(AssetId asset, Name slot) const noexcept;
    // asset을 놓거나 다시 읽었다. 다음 재생이 다시 알린다.
    void ForgetMissingLayers(AssetId asset) noexcept;

    Result<AnimationCompositionPlayBlend>
    ResolveBlend(SkeletalMeshComponent& owner,
                 const AnimationCompositionBlendOverride& blend) noexcept;
    Result<Optional<AnimationCompositionPlayBlend>>
    ResolveBlend(SkeletalMeshComponent& owner,
                 const Optional<AnimationCompositionBlendOverride>& blend) noexcept;
    // 지금 재생 중인 것에 쓸 블렌드 아웃이다. 메시에 없는 프로필이면 InvalidArgument다.
    Result<Optional<AnimationCompositionPlayBlend>>
    ResolveBlendOut(SkeletalMeshComponent& owner,
                    const Optional<AnimationCompositionBlendOverride>& blend) noexcept;
    Result<AnimationCompositionPlaySettings>
    ResolveSettings(SkeletalMeshComponent& owner,
                    const AnimationCompositionPlayOptions& options) noexcept;

    // 지금 재생을 받아들일 수 있는 컴포넌트인지다.
    static Result<void> CheckPlayable(const SkeletalMeshComponent& owner) noexcept;
    // 바로 시작하거나 로드를 기다리게 한다. clip은 클립 재생일 때만 있다.
    Result<AnimationCompositionHandle>
    Begin(SkeletalMeshComponent& owner, AssetId asset,
          const AnimationCompositionPlaySettings& settings,
          const Optional<AnimationSlotClipSettings>& clip) noexcept;
    // 재생을 시작하고 Started를 낸다. 실패하면 아무것도 바뀌지 않는다.
    Result<void> Start(SkeletalMeshComponent& owner, Entry& entry,
                       SharedPtr<const AnimationCompositionData> data,
                       AnimationCompositionHandle handle,
                       const AnimationCompositionPlaySettings& settings, bool paused) noexcept;
    Result<void> Enqueue(AnimationCompositionHandle handle, AssetId asset,
                         const AnimationCompositionPlaySettings& settings,
                         const Optional<AnimationSlotClipSettings>& clip,
                         SharedPtr<const AnimationCompositionData> data) noexcept;
    // 로드한 entry를 기다리던 재생에 자료를 준다. 만들지 못한 재생은 취소로 표시한다.
    void FillWaiting(const Entry& entry) noexcept;
    // 시작할 수 있게 된 재생을 요청한 순서로 모두 시작한다.
    void StartReady(SkeletalMeshComponent& owner) noexcept;
    void StartWaiting(SkeletalMeshComponent& owner, Waiting& waiting) noexcept;
    // 관성 블렌드를 쓰는 에셋이면 처음 재생하기 전에 pose를 기억하기 시작한다.
    static void PrepareInertialPose(SkeletalMeshComponent& owner,
                                    const LoadedAsset& loaded) noexcept;

    // slotGroup에 적힌 취소의 이유다. 없으면 None이다.
    static AnimationCompositionNotStartedReason FindGroupCancel(const Waiting& waiting,
                                                                Name slotGroup) noexcept;
    // waiting이 정지됐거나 나중 재생으로 바뀌었는지다. 아니면 None이다.
    AnimationCompositionNotStartedReason CancelReason(const Waiting& waiting) const noexcept;
    // cancelled를 표시한 재생을 하나씩 빼며 NotStarted를 낸다.
    void FlushCancelled(SkeletalMeshComponent& owner) noexcept;
    void CancelAll(SkeletalMeshComponent& owner,
                   AnimationCompositionNotStartedReason reason) noexcept;

    // --- 다른 재생을 따르기(6.12절) ---

    // mesh의 재생 상태로 function을 부른다. mesh가 없거나 재생한 적이 없으면 부르지 않는다.
    template <class Function>
    void ReadCompositionsOf(const SkeletalMeshComponent& owner, ObjectHandle mesh,
                            Function&& function) const noexcept;
    // 따르거나 이끌 수 있는 재생인지다. 오류: 끝났으면 StaleHandle, 블렌드 아웃 중이면 Unsupported.
    Result<void> CheckFollowable(AnimationCompositionHandle handle) const noexcept;
    FollowLink* FindFollow(AnimationCompositionHandle handle) noexcept;
    const FollowLink* FindFollow(AnimationCompositionHandle handle) const noexcept;
    // link를 더하면 따르는 관계가 고리가 되는지다.
    bool LeadsBack(const SkeletalMeshComponent& owner, const FollowLink& link) const noexcept;
    // 진행 중인 재생이 따르기 시작한다. leader가 로드를 기다리면 제자리에서 기다린다.
    Result<void> Join(const SkeletalMeshComponent& owner, const FollowLink& link) noexcept;
    // 기다리던 재생 handle이 시작했다. 따를 것이 있으면 따르기 시작한다.
    void JoinStarted(SkeletalMeshComponent& owner, AnimationCompositionHandle handle) noexcept;
    // 다른 메시의 leader가 지나간 구간을 가져오고, 끝난 관계를 풀고, Tick 간선을 맞춘다.
    void TakeLeaderPaths(SkeletalMeshComponent& owner) noexcept;
    // 구간을 가져온다. 관계가 끝났으면 거짓이다.
    bool TakeLeaderPath(const SkeletalMeshComponent& owner, const FollowLink& link) noexcept;
    // 재생을 모두 끝낸 뒤에 남은 관계와 간선을 정리한다.
    void ReleaseFollows(SkeletalMeshComponent& owner) noexcept;
    void UpdateTimingEdges(SkeletalMeshComponent& owner) noexcept;
    Result<void> CollectTimingEdges(const SkeletalMeshComponent& owner,
                                    Array<TimingEdge>& out) const noexcept;
    // owner의 애니메이션 시간을 자기 Tick에서 진행하는 이동 컴포넌트다.
    static Result<void> CollectTimeMovers(const SkeletalMeshComponent& owner,
                                          Array<ObjectHandle>& out) noexcept;
    static bool HasEdge(Span<const TimingEdge> edges, const TimingEdge& edge) noexcept;

    bool AdvanceFrame(SkeletalMeshComponent& owner, double delta,
                      AnimationCompositionRootMotionScope scope) noexcept;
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
    Array<MissingLayer> missingLayers_;
    Array<FollowLink> follows_;
    // 따르느라 World에 건 간선이다.
    Array<TimingEdge> timingEdges_;
    AnimationCompositionPlayer player_;
    SkeletalMeshSlotLayers slotLayers_;
    // AddGraphRootMotion의 작업 버퍼다.
    Array<AnimationSlotPlayback> slotPlaybacks_;
    RandomStream random_;
    uint64 useCounter_ = 0;
    bool eventsHeld_ = false;
    bool draining_ = false;
    bool silent_ = false;
    // Ended를 냈고 allAnimationCompositionsEnded를 아직 판단하지 않았다.
    bool endedSeen_ = false;
};

} // namespace rocks
