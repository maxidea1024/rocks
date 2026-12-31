#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <MotionWarping/MotionWarpEventSettings.h>
#include <MotionWarping/MotionWarpRuleEffect.h>
#include <MotionWarping/MotionWarpRuleOutcome.h>
#include <MotionWarping/MotionWarpViewpoint.h>
#include <MotionWarping/MotionWarpWindowEnd.h>
#include <MotionWarping/RootMotionScaleEventSettings.h>
#include <MotionWarpingWorld/MotionWarpCondition.h>
#include <MotionWarpingWorld/MotionWarpTarget.h>
#include <MotionWarpingWorld/MotionWarpTargetScriptValue.h>
#include <MotionWarpingWorld/MotionWarpWindowInfo.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>
#include <World/Movement/IRootMotionModifier.h>

namespace rocks {

struct AnimationCompositionRootMotionSource;

namespace detail {
class MotionWarpDrawSource;
struct MotionWarpPlayback;
struct MotionWarpingState;
} // namespace detail

// 소유 Actor의 root motion을 고쳐, 애니메이션 컴포지션의 구간이 끝날 때 목표에 닿게 한다
// (Docs/Design/MotionWarping 4.3절, UE UMotionWarpingComponent). 구간은 컴포지션의 이벤트에 실은
// MotionWarpEventSettings이고, 게임은 그 이름의 목표를 준다. 캐릭터와, 스켈레탈 메시가 스스로
// 옮기는 Actor에서 쓴다.
//
// 사용 예(담을 넘는다. 높이를 맞추므로 재생하기 전에 Flying으로 바꾼다):
//   (void)movement.SetMovementMode(MovementMode::Flying);
//   (void)warping.SetTargetTransform(names.ledge, ledge, facingWall);
//   auto vault = mesh.PlayAnimationComposition(vaultAsset);
//
// - 목표는 재생하기 전이나 재생 중에 준다. 지울 때까지 남고 저장하지 않는다. 목표가 없는 구간은
//   애니메이션 그대로 움직인다.
// - 컴포넌트 하나가 Actor의 모든 재생을 본다. 둘을 붙이면 컴포넌트 목록의 앞 하나만 일한다.
// - 끄거나(SetEnabled(false)) 없애면 지나던 구간이 끝나고 움직임을 고치지 않는다. 시작을 알린
//   구간은 이때도 끝을 알린다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Motion Warping", Category = "Animation")
class ROCKS_MOTIONWARPINGWORLD_API MotionWarpingComponent : public Component,
                                                            public IRootMotionModifier {
    ROCKS_GENERATED_BODY()

public:
    explicit MotionWarpingComponent(Allocator& allocator) noexcept;
    ~MotionWarpingComponent() noexcept override;

    // --- 목표 ---

    // 이름이 같은 목표를 바꾸거나 더한다. 다음 이동부터 쓴다. 움직이는 목표(follows)면 목표를
    // 옮기는 것이 이 Actor를 옮기는 것보다 먼저 Tick하게 한다. 이 순서는 다음 Tick 단계부터
    // 맞으므로, 같은 프레임에 준 목표는 한 프레임 늦은 자리를 쓸 수 있다. 목표를 다른 것에 옮겨
    // 붙이면 다음에 목표를 주거나 구간에 들어설 때 순서를 다시 맞춘다.
    //
    // 오류(앞의 목표가 남는다): 이름이 비었거나, 자리·방향·차이가 유한하지 않거나, component가
    // World에 등록되지 않았으면 InvalidArgument. OutOfMemory.
    Result<void> SetTarget(const MotionWarpTarget& target) noexcept;
    Result<void> SetTargetTransform(Name name, const Vec3d& location,
                                    const Rotator<double>& rotation) noexcept;
    // component의 본이나 소켓을 따라가는 목표다. bone이 비어 있으면 component를 따라간다. 고정된
    // 자리나 떨어진 자리는 SetTarget으로 준다.
    Result<void> SetTargetComponent(Name name, WeakObjectRef<SceneComponent> component,
                                    Name bone = {}) noexcept;
    // 목표와 그 규칙을 없앤다. 오류: 둘 다 없으면 NotFound.
    Result<void> RemoveTarget(Name name) noexcept;
    // 목표와 규칙을 모두 없앤다.
    ROCKS_FUNCTION(ScriptCallable) void RemoveAllTargets() noexcept;

    // 없으면 null이다. 목표를 바꾸기 전까지 유효하다. 컴포넌트를 목표로 했으면 location과
    // rotation은 마지막으로 읽은 자리다.
    const MotionWarpTarget* FindTarget(Name name) const noexcept;
    // 순서는 뜻이 없다. 목표를 바꾸기 전까지 유효하다.
    Span<const MotionWarpTarget> Targets() const noexcept {
        return targets_.View();
    }

    // --- 목표의 규칙 ---

    // conditions가 모두 맞으면 target에 effect를 적용하는 규칙을 더한다(Docs/Design/MotionWarping
    // 2.4절 — UE AddSwitchOffCondition). 지나는 구간이 쓰는 목표만, 이번 움직임을 쓰기 전의
    // Actor에서 잰다. 목표보다 먼저 더해도 되고, 똑같은 규칙이 있으면 그대로 둔다. 규칙이 여럿이면
    // 저마다 적용한다. 목표를 다시 줘도 규칙은 남으므로, 상대를 바꿀 때는 먼저 지운다.
    //
    // 사용 예(상대가 3m 넘게 달아나면 멈추고, 2.8m 안으로 돌아오면 다시 맞춘다):
    //   MotionWarpCondition far;
    //   far.value = 300.0;
    //   far.margin = 20.0;
    //   far.measuresComponent = true;
    //   far.component = opponentRoot;
    //   warping.RemoveTargetRules(names.opponent);
    //   auto added = warping.AddTargetRule(names.opponent, MotionWarpRuleEffect::KeepAnimation,
    //                                      Span<const MotionWarpCondition>(&far, 1));
    //
    // 오류(앞의 규칙이 남는다): 이름이나 조건이 비었거나, 쓸 수 없는 문턱이거나
    // (IsUsableMotionWarpThreshold), measuresComponent인데 component가 World에 등록되지 않았거나,
    // 거짓인데 component를 줬으면 InvalidArgument. OutOfMemory.
    Result<void> AddTargetRule(Name target, MotionWarpRuleEffect effect,
                               Span<const MotionWarpCondition> conditions) noexcept;
    // 그 목표의 규칙을 모두 없앤다. 없어도 된다.
    void RemoveTargetRules(Name target) noexcept;

    // --- 구간 ---

    // 지금 지나는 구간을 out 뒤에 덧붙인다. 끈 구간도 들어간다. beforeUpdate 안에서는 이번 진행에서
    // 들어서는 구간도 들어간다. 오류: 할당 실패. 그때 out은 그대로다.
    Result<void> CopyActiveWindows(Array<MotionWarpWindowInfo>& out) const noexcept;
    // name을 목표로 하는 구간을 지나는 중인지다. 목표가 없어도 참이고, 끈 구간이면 거짓이다.
    bool IsInWindow(Name name) const noexcept;
    // 지나는 구간을 모두 끈다. 구간을 벗어날 때까지 다시 켜지지 않는다. beforeUpdate 안에서는 이번
    // 진행에서 들어서는 구간도 끈다. 그런 구간은 시작과 끝을 알리지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void DisableActiveWindows() noexcept;

    // 재생 handle의 타임라인에 구간을 더한다. 에셋의 구간 뒤에 적용하고, 재생이 끝나면 없어진다.
    // 이미 지난 자리여도 다시 지나면 쓴다. 로드를 기다리는 재생에도 더할 수 있다.
    //
    // 사용 예(코드로 만든 공격의 앞부분을 상대에게 맞춘다):
    //   MotionWarpEventSettings settings(allocator);
    //   settings.target = names.opponent;
    //   if (auto added = warping.AddWindow(attack, 0.1f, 0.4f, Move(settings)); !added) { ... }
    //
    // 오류: 이 Actor의 메시에 없는 재생이면 StaleHandle. 0 <= start < end가 아니거나 유한하지
    // 않거나 설정이 규칙을 어기면(FindMotionWarpSettingsProblem) InvalidArgument. OutOfMemory.
    Result<void> AddWindow(AnimationCompositionHandle handle, float start, float end,
                           MotionWarpEventSettings&& settings) noexcept;
    Result<void> AddWindow(AnimationCompositionHandle handle, float start, float end,
                           const RootMotionScaleEventSettings& settings) noexcept;

    // --- 디버그 표시 ---

    // 구간을 지나는 동안의 경로(빨강은 애니메이션, 초록은 고친 것)와 목표, 남은 거리를 그린다. 출시
    // 빌드에서는 아무 일도 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void SetDrawsWarps(bool draws) noexcept;
    // 지금 그리는지다. 콘솔 변수 motion_warping.debug_draw를 켜도 참이다.
    bool IsDrawingWarps() const noexcept;

    // 엔진이 Actor를 옮기기 전에 부른다.
    Transform3f ModifyRootMotion(const RootMotionModifierContext& context,
                                 const Transform3f& motion) noexcept override;

    // --- Sparks ---

    // 오류는 SetTarget과 같고, 이름을 넣을 수 없으면 이름 pool의 오류다. World에 없거나 World에
    // 이름 pool이 없으면 Unsupported다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetTarget")
    Result<void> ScriptSetTarget(const MotionWarpTargetScriptValue& target) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveTarget")
    Result<void> ScriptRemoveTarget(StringView name) noexcept;
    // 오류는 AddTargetRule과 같고, 이름은 SetTarget과 같다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddTargetRule")
    Result<void> ScriptAddTargetRule(StringView target, MotionWarpRuleEffect effect,
                                     const Array<MotionWarpCondition>& conditions) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveTargetRules")
    void ScriptRemoveTargetRules(StringView target) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "HasTarget")
    bool ScriptHasTarget(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "IsInWindow")
    bool ScriptIsInWindow(StringView name) const noexcept;

    // --- 알림 ---

    // 구간을 지나는 진행에서 목표를 읽고 계산하기 전이다(UE OnPreUpdate). 이번 진행의 목표를 정할
    // 마지막 기회다. 재생을 멈추거나 새로 시작해도 이미 지나간 시간의 움직임은 그대로 계산한다.
    // Sparks의 처리기는 계산이 끝난 뒤에 돌므로 Sparks에는 없다.
    //
    // 사용 예(들어설 때 가장 가까운 손잡이를 고른다):
    //   (void)warping.beforeUpdate.TryAddLambda(
    //       [&](WeakObjectRef<MotionWarpingComponent>) noexcept {
    //           windows.Clear();
    //           (void)warping.CopyActiveWindows(windows);
    //           for (const MotionWarpWindowInfo& window : windows) {
    //               if (window.isStarting) { ChooseHandle(window.target); }
    //           }
    //       });
    ROCKS_PROPERTY(Category = "Motion Warping", Params = "component")
    Event<WeakObjectRef<MotionWarpingComponent>> beforeUpdate;
    // 구간에 들어선 진행의 계산이 끝난 뒤다(UE OnWarpBegin). 여기서 준 목표는 다음 진행부터 쓴다.
    ROCKS_PROPERTY(Category = "Motion Warping", Params = "component,window")
    Event<WeakObjectRef<MotionWarpingComponent>, const MotionWarpWindowInfo&> windowBegan;
    // 구간이 끝난 뒤다(UE OnWarpEnd).
    ROCKS_PROPERTY(Category = "Motion Warping", Params = "component,window,reason")
    Event<WeakObjectRef<MotionWarpingComponent>, const MotionWarpWindowInfo&, MotionWarpWindowEnd>
        windowEnded;

    // Sparks의 WindowBegan과 WindowEnded다. 위의 알림을 낸 바로 뒤에 목표의 이름을 문자열로 바꿔
    // 낸다. Sparks 처리기는 다음 스크립트 단계에 돈다.
    ROCKS_PROPERTY(ScriptAssignable, ScriptName = "WindowBegan", Category = "Motion Warping",
                   Params = "window,target")
    Event<const MotionWarpWindowInfo&, const String&> scriptWindowBegan;
    ROCKS_PROPERTY(ScriptAssignable, ScriptName = "WindowEnded", Category = "Motion Warping",
                   Params = "window,target,reason")
    Event<const MotionWarpWindowInfo&, const String&, MotionWarpWindowEnd> scriptWindowEnded;

    // 컴포지션이 쓰는 클립의 이벤트에 있는 구간도 찾는다(UE
    // bSearchForWindowsInAnimsWithinMontages). 재생의 움직임을 처음 볼 때의 값을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Motion Warping", DisplayName = "Use Clip Windows",
                   Help = "Also uses the warp windows of the animation clips inside a composition.")
    bool usesClipWindows = false;

    // SetDrawsWarps의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Motion Warping", DisplayName = "Draw Warps",
                   Help = "Draws the animated and the warped path, the targets and the distance "
                          "left to them.")
    bool drawsWarps = false;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnDisable() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    // 실행 상태를 처음 쓸 때 만든다. 오류: OutOfMemory.
    Result<void> EnsureState() noexcept;

    // --- 목표(MotionWarpingTargets.cpp) ---

    // 지금 목표의 자리를 읽어 targets_와 상태에 적는다.
    void ReadTarget(usize index) noexcept;
    // 목표로 삼은 컴포넌트나 본의 World 변환이다. 사라졌으면 비어 있다.
    Optional<Transform> ReadTargetComponent(usize index) noexcept;
    // MotionWarpOffsetSpace::TowardOwner의 축을 정한다.
    void PlaceOwnerAxes(usize index) noexcept;
    // 움직이는 목표에 맞춰 Tick 간선을 다시 건다.
    void UpdateTargetEdges() noexcept;
    // 같은 이름의 목표 번호다. 없으면 목표의 수다.
    usize TargetIndex(Name name) const noexcept;
    // World에 등록되어 자리를 읽을 수 있는 컴포넌트인지다.
    bool IsUsableComponent(ObjectHandle component) const noexcept;
    // 쓸 때마다 자리를 읽는 목표인지다.
    static bool IsFollowing(const MotionWarpTarget& target) noexcept;

    // --- 목표의 규칙(MotionWarpingRules.cpp) ---

    // 없앤 것이 있으면 참이다.
    bool EraseTargetRules(Name target) noexcept;
    // 이번 진행이 지나는 구간의 목표에 규칙을 적용한다. actor는 움직이기 전의 자리다.
    void ApplyTargetRules(const Transform& actor, const Vec3d& up) noexcept;
    // index번째 목표의 규칙을 보고 맞은 것을 모은다. 따라가는 목표는 지금 자리를 읽는다.
    MotionWarpRuleOutcome CheckTargetRules(usize index, const MotionWarpViewpoint& viewpoint,
                                           bool isContinuing) noexcept;

    // --- 진행(MotionWarpingUpdate.cpp) ---

    // 이번 진행의 재생을 자기 버퍼로 옮긴다. 메시가 준 움직임이 아니면 거짓이다.
    bool CopyAdvance(ObjectHandle mesh) noexcept;
    // 이번 진행이 지나는 구간이 있는지다. 처음 들어서는 구간에 표시한다.
    bool MarkPassingWindows() noexcept;
    void ClearStartingMarks() noexcept;
    Transform3f WarpAdvance(const RootMotionModifierContext& context,
                            const Transform3f& unchanged) noexcept;
    // 계산하지 않은 진행의 끝난 구간을 정리한다.
    void SettleAdvance() noexcept;
    void ReadTargetsForWindows(detail::MotionWarpPlayback& playback) noexcept;
    // 이번 진행에서 구간을 맞출 재생인지다. 다른 재생이 전체를 대신하거나 메시가 바뀌었으면
    // 거짓이다.
    bool IsWarped(const AnimationCompositionRootMotionSource& source) const noexcept;
    // 이번 진행에서 끝난 구간 가운데 높이를 쓰지 않는 이동 때문에 목표의 높이에 닿지 못한 것을
    // 알린다. mesh는 진행한 뒤의 메시 자리다.
    void WarnMissedHeights(detail::MotionWarpPlayback& playback, const Vec3d& mesh,
                           const RootMotionModifierContext& context) noexcept;

    // 이번 진행의 재생 가운데 이미 지나고 있는 구간이 있는지다.
    bool IsAnyWindowOpen() noexcept;
    // 이번 진행이 지난 구간의 목표를 그리는 쪽에 준다.
    void DrawTargets(const RootMotionModifierContext& context) noexcept;

    // --- 재생(MotionWarpingPlaybacks.cpp) ---

    detail::MotionWarpPlayback* FindPlayback(AnimationCompositionHandle handle) noexcept;
    // 기록이 없으면 만든다. 오류: OutOfMemory.
    Result<void> EnsurePlayback(AnimationCompositionHandle handle, ObjectHandle mesh) noexcept;
    // 재생 자료를 처음 보았을 때 에셋의 구간을 모은다. 실패하면 Warning을 낸다.
    void CollectWindows(detail::MotionWarpPlayback& playback) noexcept;
    // 재생 하나를 Tick에서 살핀다. 기록을 지워도 되면 참이다.
    bool SettlePlayback(detail::MotionWarpPlayback& playback) noexcept;
    void InterruptAll() noexcept;
    Result<ObjectHandle> FindPlayingMesh(AnimationCompositionHandle handle) const noexcept;
    Result<detail::MotionWarpPlayback*> PrepareWindow(AnimationCompositionHandle handle,
                                                      float start, float end) noexcept;
    // 이 컴포넌트의 Tick이 메시와 이동 컴포넌트의 Tick 뒤에 오게 한다.
    void FollowTicks(ObjectHandle mesh) noexcept;

    // 쌓인 알림을 차례대로 낸다. 처리기 안에서 쌓인 것은 바깥 호출이 이어서 낸다.
    void SendNotices() noexcept;
    void SendScriptNotice(const MotionWarpWindowInfo& window, bool began,
                          MotionWarpWindowEnd reason) noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() Array<MotionWarpTarget> targets_;
    ROCKS_NATIVE() UniquePtr<detail::MotionWarpingState> state_;
    ROCKS_NATIVE() UniquePtr<detail::MotionWarpDrawSource> drawing_;
};

} // namespace rocks
