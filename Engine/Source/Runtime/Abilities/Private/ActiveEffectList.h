#pragma once

#include "ActiveEffect.h"
#include "EffectRuleCalls.h"
#include "EffectScheduleKind.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectEventKind.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRefusal.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/EffectCancelWhen.h>
#include <Abilities/EffectExecutionTemplate.h>
#include <Abilities/EffectLinkTemplate.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>
#include <World/WorldTypes.h>

namespace rocks {

class EffectExecutionOutput;
struct AbilityEffectQuery;

namespace detail {

class AbilityStateRestorer;
class AbilitySystemState;
struct AbilityWorldState;

// 컴포넌트에 붙어 있는 효과의 목록이다(UE FActiveGameplayEffectsContainer — Docs/Design/Abilities
// 4장). 게임 코드를 부르는 동안에는 지운 효과를 표시만 하고, 바깥의 일이 끝날 때 비운다(ABD7).
// 표시한 효과는 어떤 조회에도 나오지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API ActiveEffectList {
public:
    // 모두 빼라는 수다.
    static constexpr uint32 AllStacks = NumericLimits<uint32>::Max();

    // 태그 조건을 한 번 보는 동안 효과 하나의 억제가 바뀌어도 되는 횟수다. 넘으면 효과들의 태그가
    // 서로를 끝없이 뒤집는 것이다(5.3절).
    static constexpr uint32 MaxFlips = 16;

    using Inhibition = ActiveEffect::Inhibition;

    // world는 AbilityWorldSubsystem의 상태다. null이면 효과를 적용하지 못한다.
    ActiveEffectList(AbilitySystemState& owner, const SharedPtr<AbilityWorldState>& world,
                     Allocator& allocator) noexcept;
    ~ActiveEffectList();

    ActiveEffectList(const ActiveEffectList&) = delete;
    ActiveEffectList& operator=(const ActiveEffectList&) = delete;

    // --- 적용 ---

    // original을 베껴 적용한다. 거절은 오류가 아니다. 오류: 떠나는 컴포넌트거나 world가 없으면
    // NotReady, 수치를 세는 가운데면 Busy, 태그 사전이 다르면 InvalidArgument, 태그 사전이 없는
    // World에 태그를 주면 Unsupported, 태그의 수가 넘치면 Overflow, 할당 실패. 그때는 이 효과가 한
    // 일이 없다.
    Result<AbilityEffectApplied> Apply(const EffectSpecState& original) noexcept;

    // spec을 지금 적용하면 받을지를 본다. 적용하지도 알리지도 않는다. 면역, 규칙의 CanApply, 크기와
    // 기간의 셈, 쌓기의 한도를 본다. 확률이 있는 효과는 물을 때마다 답이 다를 수 있다. 받을 것이면
    // spec에 대상과 셈한 크기가 남는다. 반환: 거절할 이유다. 오류: NotReady, Busy, 태그 사전이
    // 다르면 InvalidArgument, 할당 실패.
    Result<AbilityEffectRefusal> Rehearse(const SharedPtr<EffectSpecState>& spec) noexcept;

    // 아래의 셋은 알림을 받는 쪽이 서로를 AbilityWorldState::MaxDepth보다 깊이 부르면 Error를
    // 남기고 CapacityExceeded다.

    // stacks만큼 뺀다. 남은 것이 없으면 지운다. 오류: 없는 효과면 NotFound, 0이면 InvalidArgument,
    // 수치를 세는 가운데면 Busy.
    Result<void> Remove(uint64 serial, uint32 stacks) noexcept;

    // query에 맞는 효과마다 stacks만큼 뺀다. 고른 뒤에 뺀다. 반환: 뺀 효과의 수다. 오류(그대로):
    // 0이면 InvalidArgument, 수치를 세는 가운데면 Busy, 고르지 못하면 MatchesQuery와 같다.
    Result<uint32> RemoveMatching(const AbilityEffectQuery& query, uint32 stacks) noexcept;

    // 자신의 태그나 주는 태그가 tags에 드는 효과를 모두 지운다. 반환과 오류는 위와 같다.
    Result<uint32> RemoveWithTags(const tags::TagIdSet& tags) noexcept;

    // --- 붙은 효과 고치기 ---

    // 아래의 넷은 알림을 받는 쪽이 서로를 AbilityWorldState::MaxDepth보다 깊이 부르면 Error를
    // 남기고 CapacityExceeded다.

    // 시작부터의 기간을 정한다. 지난 시각이 되면 다음 처리에서 끝난다. 일정의 일을 하는 동안에는
    // 지금보다 AbilityMinimumSeconds 뒤보다 이르지 않다. 끝이 그대로면 알리지 않는다. 오류: 없는
    // 효과면 NotFound, 끝이 없는 효과면 Unsupported.
    Result<void> SetDuration(uint64 serial, double seconds) noexcept;

    // 크기를 새 레벨로 다시 센다. 기간과 주기는 그대로다. 오류(그대로): NotFound, 크기를 셈하지
    // 못하면 InvalidArgument, 수치를 세는 가운데면 Busy, 할당 실패.
    Result<void> SetLevel(uint64 serial, float level) noexcept;
    Result<void> SetCallerValue(uint64 serial, tags::TagId tag, Name name, float value) noexcept;

    // cause로 준 것을 거두거나 다시 준다. 다른 까닭이 남아 있으면 억제된 채다. 오류: NotFound,
    // 수치를 세는 가운데면 Busy, 할당 실패(다시 주지 못하면 억제된 채다).
    Result<void> SetInhibited(uint64 serial, bool inhibited,
                              Inhibition cause = Inhibition::Rule) noexcept;

    // --- 조회 ---

    // 지웠거나 없는 효과면 null이다. 다음에 게임 코드를 부를 때까지 쓴다.
    const ActiveEffect* Find(uint64 serial) const noexcept;

    AbilityEffectHandle HandleOf(const ActiveEffect& effect) const noexcept;

    // 붙은 순서로 visit(effect)를 부른다. 반환이 실패면 멈추고 그것을 돌려준다.
    template <class Visit>
    Result<void> ForEach(const Visit& visit) const noexcept {
        for (const UniquePtr<ActiveEffect>& effect : effects_) {
            if (effect->removed) {
                continue;
            }

            if (auto visited = visit(static_cast<const ActiveEffect&>(*effect)); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // query에 맞는 효과의 번호를 붙은 순서로 out 끝에 더한다. 오류: MatchesQuery와 같다.
    Result<void> Select(const AbilityEffectQuery& query, Array<uint64>& out) const noexcept;

    // 붙은 효과의 쌓인 수가 바뀔 때마다 오른다.
    uint64 StackRevision() const noexcept {
        return stackRevision_;
    }

    // tag나 그 하위 태그를 주는 효과가 둘째부터 쌓인 수의 합이다. TagCountMap은 쌓인 수와 상관없이
    // 하나로 센다. 억제된 효과는 세지 않는다.
    uint64 ExtraStacks(tags::TagId tag) const noexcept;

    // 목록을 고치거나 도는 가운데인지다.
    bool IsLocked() const noexcept {
        return locks_ != 0;
    }

    // 능력 체계의 지금(초)이다. 일정의 일을 하는 동안에는 그 일의 시각이다.
    double Now() const noexcept;

    // --- 안쪽 ---

    // 일정의 일을 한다. AbilityWorldSubsystem이 부른다.
    void RunDue(uint64 serial, EffectScheduleKind kind) noexcept;

    // 대상에 묶음이 붙었다. 그 수치가 없어 셈하지 못했던 변경을 붙인다. 반환: 붙인 것이 있는지다.
    bool OnAttributesAppeared() noexcept;

    // 다시 세는 가운데 셈할 수 있게 된 변경이 있다. 끝난 뒤 GiveWaiting이 붙인다.
    void GiveLater() noexcept;

    // 붙은 효과의 크기가 기대는, 효과 밖의 것이 바뀌었다(5.5절). 크기를 다시 센다.
    // EffectDependency가 부른다.
    void OnDependencyChanged(uint64 serial) noexcept;

    // GiveLater가 미룬 변경을 붙인다. 반환: 붙인 것이 있는지다.
    bool GiveWaiting() noexcept;

    // 받은 태그가 바뀌었다. 변경의 태그 조건을 다시 본다.
    void RefreshConditions(const tags::TagIdSet& owned) noexcept;

    // 받은 태그가 바뀌었으면 효과의 태그 조건을 다시 본다(5.3절): 억제하거나 풀고, 지운다. 그 일로
    // 태그가 또 바뀌면 바뀌지 않을 때까지 되풀이한다. 게임 코드를 부른다. passes는 되풀이해도 되는
    // 횟수이고 쓴 만큼 줄인다. 0이 되면 다음에 태그가 바뀔 때까지 보지 않는다.
    void ReviewConditions(uint32& passes) noexcept;

    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 컴포넌트가 World를 떠난다. 효과마다 ComponentLeft로 알린다. 변경은 합산에 남긴다(4.5절).
    void Close() noexcept;

private:
    // 저장한 효과로 목록을 통째로 바꾼다(10.3절).
    friend class AbilityStateRestorer;

    // 붙이기 전에 셈한 시간이다.
    struct Timing {
        double duration = 0.0;
        double fullDuration = 0.0;
        double period = 0.0;
        // 지금부터 다시 센다. 거짓이면 시작과 기간을 그대로 둔다.
        bool restarts = true;
    };

    struct Slots {
        uint32 expiry = EffectSchedule::NoSlot;
        uint32 period = EffectSchedule::NoSlot;
    };

    // 있는 동안 목록에서 지우지 않는다. 바깥의 것이 사라질 때 표시한 효과를 비운다.
    class [[nodiscard]] Lock {
    public:
        explicit Lock(ActiveEffectList& list) noexcept;
        ~Lock();

        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;

    private:
        ActiveEffectList& list_;
        SharedPtr<AbilitySystemState> hold_;
    };

    // 밖에서 부른 일 하나를 하는 동안 있다. 알림을 받는 쪽이 서로를 부르는 깊이를 센다.
    class [[nodiscard]] Nesting {
    public:
        explicit Nesting(ActiveEffectList& list) noexcept;
        ~Nesting();

        Nesting(const Nesting&) = delete;
        Nesting& operator=(const Nesting&) = delete;

        // 너무 깊은지다. 그러면 이 일을 하지 않는다.
        bool IsTooDeep() const noexcept;

    private:
        Lock lock_;
        ActiveEffectList& list_;
    };

    // 붙은 효과 하나를 고치는 동안 있다. 서로를 너무 깊이 부르면 막는다.
    class [[nodiscard]] Change {
    public:
        Change(ActiveEffectList& list, uint64 serial) noexcept;

        Change(const Change&) = delete;
        Change& operator=(const Change&) = delete;

        // 고쳐도 되는지다. 오류: 수치를 세는 가운데면 Busy, 없는 효과면 NotFound, 너무 깊으면
        // CapacityExceeded.
        Result<ActiveEffect*> Effect() const noexcept;

    private:
        Nesting nesting_;
        ActiveEffectList& list_;
        uint64 serial_ = 0;
    };

    // 면역과 규칙이 이 적용을 받는지다. tells면 면역이 막은 것을 알린다. 게임 코드를 부른다. 반환:
    // 거절할 이유다. 오류: 그 사이 컴포넌트가 떠났으면 NotReady, 나머지는 Rehearse와 같다.
    Result<AbilityEffectRefusal> CheckApplication(const SharedPtr<EffectSpecState>& spec,
                                                  bool tells) noexcept;
    // spec은 이 적용만 쓴다.
    Result<AbilityEffectApplied> ApplyChecked(const SharedPtr<EffectSpecState>& spec) noexcept;
    // 이 적용을 막는 면역이 있는 효과다. 없으면 null이다. 오류: 할당 실패.
    Result<const ActiveEffect*> FindImmunity(const EffectSpecState& spec) const noexcept;
    // 규칙이 이 적용을 받는지다(5.2절). 게임 코드를 부른다.
    bool AllowsApplication(const SharedPtr<EffectSpecState>& spec) noexcept;
    Result<AbilityEffectApplied> ApplyOwned(const SharedPtr<EffectSpecState>& spec) noexcept;
    Result<AbilityEffectApplied> ApplyInstant(const SharedPtr<EffectSpecState>& spec) noexcept;
    Result<AbilityEffectApplied> Attach(const SharedPtr<EffectSpecState>& spec) noexcept;
    // 새로 붙이거나 found에 쌓는다. 쌓을 수는 spec에 있다.
    Result<AbilityEffectApplied> AttachStacks(const SharedPtr<EffectSpecState>& spec,
                                              ActiveEffect* found) noexcept;
    void ApplyOverflow(const EffectSpecState& spec) noexcept;
    // 적용 값 spec의 EffectRemoveOther 규칙을 한다.
    void RemoveOthers(const EffectSpecState& spec) noexcept;
    // links를 적은 순서대로 건다(5.6·5.8절). links는 spec의 사본 안에 있다. effect는 spec이 붙은
    // 효과다. 즉시 효과면 null이다.
    void ApplyLinks(const EffectSpecState& spec, const Array<EffectLinkTemplate>& links,
                    EffectSpecState::LinkedData data, ActiveEffect* effect) noexcept;
    // 떨어진 효과에 이어지는 효과를 건다.
    void ApplyCompletion(const ActiveEffect& effect, AbilityEffectRemoval reason) noexcept;
    // 함께 떨어질 효과를 뺀다.
    void RemoveLinked(const ActiveEffect& effect) noexcept;
    // 번호가 link인 항목이 걸 효과를 owner에 적을 자리를 만든다. 그래서 건 뒤에는 실패하지 않는다.
    // 오류: 할당 실패. 성공하면 CloseLink를 한 번 부른다.
    Result<void> OpenLink(ActiveEffect& owner, uint32 link, uint32 stacksToRemove) noexcept;
    // 그 자리에 붙은 효과 serial을 적는다. 0이면 붙지 않은 것이다. 그 사이 owner가 떨어졌으면
    // serial도 뺀다.
    void CloseLink(ActiveEffect& owner, uint32 link, uint64 serial) noexcept;
    // spec이 이어서 부르는 효과 하나를 건다. 오류면 Error를 남긴다. 반환: 붙은 효과다. 붙지
    // 않았으면 비었다.
    AbilityEffectHandle ApplyLinked(const EffectSpecState& spec, uint32 index,
                                    EffectSpecState::LinkedData data) noexcept;
    // spec이 effect에 쌓이는 것인지다.
    static bool StacksOn(const EffectSpecState& spec, const ActiveEffect& effect) noexcept;
    // 같은 효과가 붙어 있어 쌓을 자리다. 없으면 null이다.
    ActiveEffect* FindStack(const EffectSpecState& spec) noexcept;
    // 기간과 주기를 셈한다. 오류: InvalidArgument(까닭은 로그에 있다).
    Result<Timing> CalculateTiming(const EffectSpecState& spec,
                                   const ActiveEffect* found) const noexcept;
    // spec에 필요한 일정의 자리다. effect에 이미 있는 자리는 그대로 쓴다. 오류: 할당 실패. 그때는
    // 새로 만든 자리가 없다.
    Result<Slots> MakeSlots(const ActiveEffect& effect, const EffectSpecState& spec) noexcept;
    // slots 가운데 effect의 것이 아닌 것을 버린다.
    void DropNewSlots(const ActiveEffect& effect, const Slots& slots) noexcept;
    void ReleaseSlots(ActiveEffect& effect) noexcept;
    void StartTimers(ActiveEffect& effect, const Slots& slots, const Timing& timing,
                     bool isNew) noexcept;

    ActiveEffect* FindMutable(uint64 serial) noexcept;
    // 쌓인 수를 바꾸고 알린다. 크기를 셈하지 못하면 앞의 크기를 지킨다.
    void ChangeStacks(ActiveEffect& effect, uint32 stacks) noexcept;
    void RestartDuration(ActiveEffect& effect) noexcept;
    void RestartPeriod(ActiveEffect& effect) noexcept;
    // 떨어질 때의 효과까지 건다.
    void RemoveAll(ActiveEffect& effect, AbilityEffectRemoval reason) noexcept;
    // 붙이다 실패한 효과를 되돌린다. 붙은 적이 없는 것이라 떨어질 때의 효과를 걸지 않는다.
    void Undo(ActiveEffect& effect) noexcept;
    // 준 것을 거두고 규칙에 알린다.
    void Detach(ActiveEffect& effect, AbilityEffectRemoval reason) noexcept;
    // 함께 떨어질 효과를 빼고 Removed를 알린다.
    void FinishRemoval(ActiveEffect& effect) noexcept;
    // Removed를 아직 알리지 않았으면 알린다.
    void TellRemoval(ActiveEffect& effect) noexcept;
    // stacks만큼 뺀다. 남은 것이 없으면 이유 Removed로 지운다.
    void RemoveStacks(ActiveEffect& effect, uint32 stacks) noexcept;
    // 아직 붙어 있는 효과마다 stacks만큼 뺀다. 반환: 뺀 효과의 수다.
    uint32 RemoveSelected(const Array<uint64>& serials, uint32 stacks) noexcept;

    // effect의 지금 규칙을 부르는 데 쓰는 것이다.
    EffectRuleCalls RulesOf(const ActiveEffect& effect) noexcept;
    // 새로 붙은 효과의 규칙을 시작하고 준 것을 준다. 오류: 할당 실패. 그때는 효과를 지웠다.
    Result<void> StartRules(ActiveEffect& effect) noexcept;
    // 규칙마다 OnAttached를 부른다. restored면 저장한 상태에서 돌아온 효과다. 반환: 모두 참인지다.
    bool AttachRules(const ActiveEffect& effect, bool restored) noexcept;
    // 억제의 까닭을 더하거나 뺀다. 억제가 바뀌면 거두거나 주고 알린다. 오류: 다시 주다가 할당 실패.
    // 그때는 억제된 채다.
    Result<void> ChangeInhibition(ActiveEffect& effect, Inhibition cause, bool inhibited) noexcept;
    // 억제가 마지막으로 알린 것과 다르면 규칙과 감시자에게 알린다.
    void TellInhibition(ActiveEffect& effect) noexcept;
    // 효과가 주는 능력을 지금 상태에 맞춘다(5.9절). 붙어 있고 억제되지 않았으면 주고, 아니면
    // 거둔다. 게임 코드를 부른다.
    void SyncAbilities(ActiveEffect& effect) noexcept;
    // spec이 when에 취소하는 능력을 취소한다.
    void CancelAbilities(const EffectSpecState& spec, EffectCancelWhen when) noexcept;
    Result<void> GiveBack(ActiveEffect& effect) noexcept;
    void ReviewEffect(ActiveEffect& effect) noexcept;
    void RunPeriod(ActiveEffect& effect) noexcept;
    void Expire(ActiveEffect& effect) noexcept;
    // 고친 적용 값으로 크기를 다시 셈해 넣는다. 오류면 앞의 크기 그대로다.
    Result<void> ApplyChange(ActiveEffect& effect) noexcept;

    // 주기 효과를 한 번 실행한다. 크기를 셈하지 못하면 건너뛴다.
    void ExecutePeriodic(ActiveEffect& effect) noexcept;
    // calls의 적용 값이 셈한 변경과 실행 계산을 바탕값에 하고, 연출 신호와 Executed를
    // 보낸다(4.2절). 반환: 쓰지 못한 변경의 수. 오류: 할당 실패. 그때는 한 일이 없다.
    Result<uint32> Execute(const EffectRuleCalls& calls) noexcept;
    struct Execution;
    // 바탕값에 변경 하나를 한다. 대상에 그 수치가 없거나 묶음이 막으면 하지 않는다. 쓰지 못하면
    // execution에 센다.
    void ChangeBase(Execution& execution, const AttributeKey& attribute, AttributeOp op,
                    float magnitude) noexcept;
    // 효과의 index번째 실행 항목을 한다(5.6절). 계산이 실패하면 Error를 남기고 그 항목은 아무 일도
    // 하지 않는다.
    void RunExecution(Execution& execution, uint32 index) noexcept;
    Result<void> Calculate(const Execution& execution, const EffectExecutionTemplate& entry,
                           EffectExecutionOutput& output) noexcept;

    // 바뀐 태그와 수치를 다시 세고 알린다. 실패하면 Error를 남기고 다음에 다시 센다.
    void Settle() noexcept;
    // 붙은 효과의 일을 알린다. 이미 지운 효과면 Removed만 알린다.
    void Raise(AbilityEffectEventKind kind, const ActiveEffect& effect) noexcept;
    // 알린 수와 다르면 알린다.
    void RaiseStacks(ActiveEffect& effect) noexcept;
    // 대상과 원본에 적용을 알린다. effect가 null이면 즉시 효과다.
    void RaiseApplied(const SharedPtr<EffectSpecState>& spec, ActiveEffect* effect) noexcept;
    // 쌓인 수는 effect의 지금 것이다. spec은 그 사이에 바뀐 앞의 적용 값일 수 있다.
    AbilityEffectEvent MakeEvent(AbilityEffectEventKind kind, const EffectSpecState& spec,
                                 const ActiveEffect* effect) const noexcept;
    void Sweep() noexcept;

    AbilitySystemState& owner_;
    SharedPtr<AbilityWorldState> world_;
    Allocator* allocator_;
    // 붙은 순서다.
    Array<UniquePtr<ActiveEffect>> effects_;
    uint64 nextSerial_ = 1;
    uint64 stackRevision_ = 0;
    // 태그 조건을 마지막으로 본 때의 TagCountMap::Revision이다.
    uint64 reviewedRevision_ = 0;
    // 태그가 그대로여도 다시 본다. 태그 조건이 있는 효과가 붙었거나 쌓으면서 조건이 바뀌었다.
    bool reviewsAgain_ = false;
    uint32 locks_ = 0;
    bool givesLater_ = false;
    bool closing_ = false;
};

} // namespace detail

} // namespace rocks
