#pragma once

#include "AbilityGrant.h"
#include "AbilityInstance.h"
#include "AbilityWorldState.h"
#include "InputTagCounts.h"
#include "TagCountMap.h"

#include <Abilities/AbilityActivation.h>
#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityActivationReasons.h>
#include <Abilities/AbilityCooldownTime.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityGrantOptions.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityRemoval.h>
#include <Abilities/AbilityStartCause.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/ConfirmAnswer.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <Tags/TagIdSet.h>
#include <World/WorldTypes.h>

namespace rocks {

class Ability;
class AbilityTask;
class GameplayTask;
struct TagCountChange;

namespace detail {

class AbilitySystemState;
struct AttachedAbilities;
class EffectSpecState;

// 컴포넌트가 받은 능력들과 도는 능력이다(Docs/Design/Abilities 6장).
//
// 능력을 부르는 동안에는 목록이 잠긴다. 그동안 온 부여와 회수, 스스로 다시 시작하기는 가장 바깥의
// 부르기가 끝난 뒤 온 순서대로 한다. 다른 능력의 시작과 끝은 미루지 않는다.
class ROCKS_ABILITIES_API AbilityList {
public:
    // 잠금 하나가 풀릴 때 하는 미룬 일의 한도다. 넘으면 능력들이 서로를 끝없이 주는 것이다.
    static constexpr uint32 MaxChanges = 1024;
    // 능력 하나를 한 프레임에 스크립트가 돌아온 뒤 다시 시작하는 한도다. 스크립트가 돌아올 때마다
    // MaxChanges를 새로 세므로 따로 둔다. World::MaxAfterScriptCalls보다 작아야 어느 능력인지
    // 알린다.
    static constexpr uint32 MaxScriptRestarts = 256;

    // Commit이 낼 것이다.
    enum class Payment : uint8 {
        CostAndCooldown,
        Cost,
        Cooldown,
    };

    // dictionary나 world가 null이면 능력을 받지 못한다.
    AbilityList(AbilitySystemState& owner, const SharedPtr<AbilityWorldState>& world,
                const tags::TagDictionary* dictionary, Allocator& allocator) noexcept;

    AbilityList(const AbilityList&) = delete;
    AbilityList& operator=(const AbilityList&) = delete;

    // --- 부여와 회수 ---

    // 능력을 받는다. 사본은 lease나 templates 가운데 하나로 준다. lease면 다 읽을 때까지
    // 기다린다. 반환: 번호. 오류: 닫혔거나 효과를 쓰지 못하는 World면 NotReady, 태그 사전이 없으면
    // Unsupported, 계산 안이면 Busy, 사전에 없는 태그면 InvalidArgument, 미룬 일이 너무 많으면
    // CapacityExceeded, 할당 실패.
    Result<uint64> Give(AssetId asset, AbilityTemplateLease&& lease,
                        const SharedPtr<const AbilityTemplateSet>& templates, float level,
                        const AbilityGrantOptions& options) noexcept;

    // 오류: NotReady, 없는 번호면 NotFound, 계산 안이면 Busy, CapacityExceeded, 할당 실패.
    Result<void> Remove(uint64 serial, AbilityRemoval how) noexcept;

    // --- 저장과 복구(10장) ---

    // 저장한 능력을 받는다. callerValues는 이 능력을 줬던 효과에 넣었던 크기다. 반환: 번호다.
    // 비었으면 능력 객체를 만들지 못했고 까닭은 로그에 있다. 오류: Give와 같다.
    Result<Optional<uint64>>
    Restore(AssetId asset, const SharedPtr<const AbilityTemplateSet>& templates, float level,
            const AbilityGrantOptions& options,
            Span<const EffectSpecState::CallerValue> callerValues) noexcept;

    // 도는 능력을 모두 취소하고 뺀다. 받기를 기다리던 것도 버린다. 부르는 동안 새로 받지 않게 하는
    // 것은 부르는 쪽의 일이다.
    void RemoveAll() noexcept;

    // 빼기로 하지 않은 능력마다 받은 순서로 visit(grant)를 부른다. 받기를 기다리는 것도 든다.
    // 반환이 실패면 멈추고 그것을 돌려준다.
    template <class Visit>
    Result<void> ForEachKept(const Visit& visit) const noexcept {
        for (const SharedPtr<AbilityGrant>& grant : grants_) {
            if (!IsKept(*grant)) {
                continue;
            }

            if (auto visited = visit(static_cast<const AbilityGrant&>(*grant)); !visited) {
                return visited;
            }
        }

        for (const Change& change : changes_) {
            if (change.kind != Change::Kind::Give || !IsKept(*change.grant)) {
                continue;
            }

            if (auto visited = visit(static_cast<const AbilityGrant&>(*change.grant)); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // 능력을 부르는 가운데인지다.
    bool IsLocked() const noexcept {
        return locks_ != 0;
    }

    // 컴포넌트가 시작했는지다.
    bool HasBegun() const noexcept {
        return begun_;
    }

    // --- 효과가 주는 능력(5.9절) ---

    // spec이 붙은 effect번 효과의 abilities를 준다. 이미 주어 남아 있는 것은 다시 주지 않는다. 주지
    // 못한 것은 Error를 남기고 넘어간다. 게임 규칙을 정하는 쪽이 아니면 주지 않는다. 게임 코드를
    // 부르므로 그 뒤에는 spec이 바뀌었을 수 있다.
    void GiveFrom(const EffectSpecState& spec, uint64 effect,
                  AttachedAbilities& abilities) noexcept;

    // 준 것을 항목의 removal대로 거둔다. 실패하지 않는다. 거둔 것이 없으면 아무 일도 하지 않는다.
    void TakeFrom(AttachedAbilities& abilities) noexcept;

    // --- AbilityKit이 주는 능력(11.2.1절) ---

    // templates의 AbilityKit에 적힌 능력을 준다. serials는 그 목록과 짝이 맞고, 준 것의 번호를
    // 적는다. 주지 못한 것은 Error를 남기고 그대로 둔다. 게임 코드를 부른다.
    void GiveKit(const SharedPtr<const AbilityTemplateSet>& templates, ObjectHandle sourceObject,
                 Array<uint64>& serials) noexcept;

    // serials의 능력을 뺀다. 0과 이미 빠진 것은 넘어간다. 실패하지 않는다. 게임 코드를 부른다.
    void TakeKit(const Array<uint64>& serials, AbilityRemoval how) noexcept;

    // --- 다시 저장한 에셋(3.7절) ---

    // 옛 사본을 쥔 능력을 새 사본으로 바꾼다. 도는 것은 모두 끝난 뒤에 바꾼다. 게임 코드를 부른다.
    void FollowTemplates() noexcept;

    // --- 시작한 컴포넌트 ---

    // 컴포넌트가 시작했다. 이때부터 스스로 시작하는 능력과 태그를 듣는 능력을 시작시킨다.
    void Begin() noexcept;

    // --- 시작과 끝 ---

    // 오류: NotReady, 없거나 빼기로 한 번호면 NotFound, 계산 안이면 Busy, 능력 객체를 만들거나
    // 태그를 걸지 못하면 그 오류.
    Result<AbilityActivation> Activate(uint64 serial) noexcept {
        return Activate(serial, StartRequest{});
    }

    // 이벤트로 시작한다. 오류: 태그가 비었거나 사전이 다르면 InvalidArgument, 나머지는 위와 같다.
    Result<AbilityActivation> Activate(uint64 serial, const AbilityEventData& event) noexcept;
    // asset으로 받은 것 가운데 첫째다.
    Result<AbilityActivation> ActivateDefinition(AssetId asset) noexcept;
    // tags를 모두 가진 능력을 받은 순서로 시작한다. tags가 비었으면 아무것도 고르지 않는다. 반환:
    // 시작한 수. 오류: NotReady, Busy, 할당 실패. 하나가 오류여도 나머지는 시작한다. 그 오류는
    // Error로 남긴다.
    Result<uint32> ActivateByTags(const tags::TagIdSet& tags) noexcept;

    // 이 이벤트를 듣는 능력을 받은 순서로 시작한다. 반환: 시작한 수. 오류: NotReady, Busy, 태그가
    // 비었거나 사전이 다르면 InvalidArgument. 하나가 오류여도 나머지는 시작한다.
    Result<uint32> SendEvent(const AbilityEventData& event) noexcept;

    // 소유자의 태그가 바뀌었다. 그 태그를 듣는 능력을 시작하거나 취소한다.
    void OnTagChanged(const TagCountChange& change) noexcept;

    // OnTagChanged를 부르지 않고 버린 변화다. 태그를 가진 동안 도는 능력만 적어 둔다.
    void OnTagDropped(const TagCountChange& change) noexcept;
    // 적어 둔 능력을 지금 태그에 맞춘다. 반환: 적어 둔 것이 있었는지다.
    bool ReviewDroppedTags() noexcept;
    // 적어 두고 아직 맞추지 않은 것을 잊는다. 반환: 있었는지다.
    bool ForgetDroppedTags() noexcept;

    // 지금 시작하면 될지를 본다. 시작하지도 알리지도 않는다. 반환: 막는 까닭이다. 오류는
    // Activate와 같다.
    Result<AbilityFailure> CanActivate(uint64 serial) noexcept;

    // CanActivate와 같은 조건을 끝까지 보고 조건마다 한 줄을 out 뒤에 더한다(11.1.1절). 반환과
    // 오류는 CanActivate와 같다. 막힌 것이 없는데 묻는 동안 능력이 빠지면 NotFound다. 오류면 out은
    // 그대로다.
    Result<AbilityFailure> Explain(uint64 serial, StringBuilderBase& out) noexcept;

    // 도는 것을 취소한다. 반환: 취소한 수. 오류: NotReady, NotFound, Busy, 할당 실패.
    Result<uint32> Cancel(uint64 serial) noexcept;
    // with 가운데 하나를 가졌고 without은 하나도 없는 능력을 취소한다. null이면 보지 않는다.
    // ignored번 능력은 그대로 둔다. 모두 고른 뒤에 취소한다. 받기를 기다리는 능력이면 받아도 스스로
    // 시작하지 않는다.
    Result<uint32> CancelMatching(const tags::TagIdSet* with, const tags::TagIdSet* without,
                                  uint64 ignored) noexcept;

    // 능력이 자신을 부르는 것이다. Ability의 계약과 같다.
    Result<void> End(AbilityInstance& instance, bool cancelled) noexcept;
    Result<void> SetCancelable(AbilityInstance& instance, bool cancelable) noexcept;
    Result<void> SetBlocking(AbilityInstance& instance, bool blocking) noexcept;

    // instance가 아직 run번 시작이면 SetCancelable과 상관없이 취소한다. 시작하는 스크립트가 오류로
    // 끝났을 때다.
    void Abort(AbilityInstance& instance, uint64 run) noexcept;

    // Sparks 클래스의 객체를 만든 뒤에만 부른다.
    const AbilityScriptFunctions& ScriptFunctions() const noexcept {
        return world_->scriptFunctions.Value();
    }

    // --- 능력이 쥔 task(7.1절) ---

    // instance가 지금 task를 시작할 수 있는지다. null이어도 된다. 오류: 계산 안이면 Busy, 돌고
    // 있지 않으면 NotReady.
    static Result<void> CheckTask(const AbilityInstance* instance) noexcept;
    // 오류는 AbilityTask::StartNew와 같다. 오류면 task는 돌지 않았다.
    Result<void> StartTask(AbilityInstance& instance, const SharedPtr<AbilityTask>& task) noexcept;
    // 능력이 아직 run번 시작이고 phase면 call을 능력의 함수처럼 부른다. 반환: 불렀는지다.
    bool CallFromTask(const SharedPtr<AbilityInstance>& instance, uint64 run, void* target,
                      void (*call)(void*) noexcept, AbilityInstance::Phase phase) noexcept;
    // instance의 객체를 주인으로 삼은 task다. 넣지 못하면 Error를 남기고, 그 task는 바로 끝난다.
    static void AddTask(AbilityInstance& instance, GameplayTask& task) noexcept;
    static void RemoveTask(AbilityInstance& instance, const GameplayTask& task) noexcept;
    static bool HasTask(const AbilityInstance& instance, const GameplayTask& task) noexcept;
    // 이름이 state인 상태를 끝낸다. 비었으면 모두다. 반환: 끝낸 수다. 오류는 CheckTask와 같다.
    Result<uint32> EndStates(AbilityInstance& instance, Name state) noexcept;
    // except만 빼고 state인 상태의 task에 끝을 알린다. 반환: 알린 수다.
    static uint32 SignalEndState(AbilityInstance& instance, Name state,
                                 const AbilityTask* except) noexcept;

    // 확인을 기다리는 쪽에 답한다. 반환: 들은 수다. 오류: NotReady, 계산 안이면 Busy,
    // CapacityExceeded.
    Result<uint32> Answer(ConfirmAnswer answer) noexcept;

    // instance가 지금 Actor를 만들 수 있는지다. OnActivate부터 OnEnd까지다. 오류: NotReady, 계산
    // 안이면 Busy, 권한이 없으면 WrongContext.
    Result<void> CheckSpawn(const AbilityInstance& instance) const noexcept;

    // --- 입력(6.7절) ---

    // 입력을 누르고 뗀다. 태그마다 수를 세고, 처음 누를 때와 마지막으로 뗄 때만 능력에 간다. 능력을
    // 시작하거나 부르므로 게임 코드를 부른다. 오류: NotReady, Unsupported, Busy, 사전에 없는
    // 태그면 InvalidArgument, 누른 수가 넘치면 Overflow, 할당 실패.
    Result<void> PressInput(tags::TagId tag) noexcept;
    Result<void> ReleaseInput(tags::TagId tag) noexcept;

    // 눌린 입력이 있는지다.
    bool HasPressedInput() const noexcept {
        return !pressedInputs_.IsEmpty();
    }

    // 눌려 있고 돌지 않는 WhileHeld 능력을 다시 시작해 본다. 조건이 맞지 않으면 알리지 않는다.
    // World가 프레임마다 부른다.
    void RetryHeldInputs() noexcept;

    // 오류는 PressInput과 같다.
    Result<void> BlockInput(tags::TagId tag) noexcept;
    // 반환: 막은 적이 있어 하나를 풀었는지다.
    Result<bool> UnblockInput(tags::TagId tag) noexcept;
    // tag나 그 상위 태그가 막혔는지다.
    bool IsInputBlocked(tags::TagId tag) const noexcept;

    // 듣는 입력을 바꾼다. tag가 비면 듣지 않는다. 눌려 있었으면 도는 능력에 뗀 것을 알린다. 오류:
    // 없는 번호면 NotFound, 나머지는 PressInput과 같다.
    Result<void> SetInputTag(uint64 serial, tags::TagId tag) noexcept;

    // --- 비용과 재사용 대기 ---

    // 비용을 내고 대기를 건다. 둘 다 되거나 둘 다 안 된다. OnActivate부터 OnEnd까지만 듣는다.
    // 반환: 내지 못한 까닭이다. 다 냈으면 None이고, 오류면 Error를 남기고 Rejected다.
    AbilityFailure Commit(AbilityInstance& instance, Payment payment) noexcept;

    // 능력이 이름으로 부르는 효과의 적용 값이다. 뺀 능력의 instance에는 부르지 않는다. 오류: 없는
    // 이름이면 NotFound, 할당 실패.
    Result<AbilityEffectSpec> MakeSpec(const AbilityInstance& instance, Name effect) noexcept;

    // 대기 중이 아니거나 아직 읽고 있으면 비었다.
    Optional<AbilityCooldownTime> CooldownRemaining(const AbilityGrant& grant) const noexcept;

    // --- 막기 ---

    // 오류: 계산 안이면 Busy.
    Result<void> SetInhibited(bool inhibited) noexcept;

    bool IsInhibited() const noexcept {
        return inhibited_;
    }

    // 게임이 태그를 막고 푼다. 능력이 막은 것과 따로 센다. 오류: 태그 사전이 없으면 Unsupported,
    // 계산 안이면 Busy, Overflow, 할당 실패(그대로).
    Result<void> Block(const tags::TagIdSet& tags) noexcept;
    // 반환: 막은 적이 없어 풀지 못한 태그의 수다.
    Result<uint32> Unblock(const tags::TagIdSet& tags) noexcept;

    // 효과가 태그를 막고 푼다(5.9절). 모두 막거나 하나도 막지 않는다. 오류: 태그 사전이 없으면
    // Unsupported, Overflow, 할당 실패.
    Result<void> BlockFromEffect(const tags::TagIdSet& tags) noexcept;
    // BlockFromEffect로 막은 것만 넘긴다.
    void UnblockFromEffect(const tags::TagIdSet& tags) noexcept;

    // 이 쪽이 게임 규칙을 정하는지다. 아니면 능력을 받지 못한다.
    bool HasAuthority() const noexcept;

    // tags 가운데 하나라도 막혔는지다.
    bool IsBlocked(const tags::TagIdSet& tags) const noexcept;

    // 막은 능력 태그다. 태그 사전이 없으면 null이다.
    const TagCountMap* BlockedTags() const noexcept {
        return blocks_.HasValue() ? &blocks_.Value() : nullptr;
    }

    const InputTagCounts& BlockedInputs() const noexcept {
        return blockedInputs_;
    }

    // --- 조회 ---

    // 받아서 처리한 능력이다. 없으면 null이다.
    const AbilityGrant* Find(uint64 serial) const noexcept;

    Span<const SharedPtr<AbilityGrant>> Grants() const noexcept {
        return grants_.View();
    }

    AbilitySystemState& Owner() const noexcept {
        return owner_;
    }

    // --- 컴포넌트가 부르는 것 ---

    // 몸 Actor가 바뀌었다.
    void OnAvatarSet() noexcept;
    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 도는 능력을 모두 취소하고 뺀다. 다시 불러도 된다. 뒤에는 모두 NotReady다.
    void Close() noexcept;

private:
    using Phase = AbilityInstance::Phase;
    using Trigger = AbilityDefinitionTemplate::Trigger;

    struct StartRequest {
        AbilityStartCause cause = AbilityStartCause::Code;
        // 이벤트나 태그로 시작한 것이 아니면 null이다. 부르는 동안만 유효하다.
        const AbilityEventData* event = nullptr;
    };

    struct Change {
        enum class Kind : uint8 {
            Give,
            Remove,
            Start
        };

        Kind kind = Kind::Give;
        AbilityRemoval how = AbilityRemoval::Cancel;
        SharedPtr<AbilityGrant> grant{};
        // Start만 쓴다. StartRequest의 것을 베낀 것이다. TagPresent면 할 때의 태그로 새로 만들므로
        // event는 비었다.
        AbilityStartCause cause = AbilityStartCause::Code;
        UniquePtr<AbilityEventData> event{};
    };

    // 목록을 잠근다. 가장 바깥의 것이 사라질 때 미룬 일을 한다.
    class Lock;
    // 이 객체를 시작하거나 끝내는 동안 둔다.
    class Using;
    // 능력들이 서로를 시작하는 깊이를 센다. 효과의 적용과 함께 센다.
    class Nesting;
    // Explain의 글을 만든다(AbilityListExplain.cpp).
    class Explainer;

    Result<void> CheckUse() const noexcept;
    // 막기를 바꿔도 되는지다. 떠나는 동안에도 된다.
    Result<void> CheckBlocks() const noexcept;
    SharedPtr<AbilityGrant> FindShared(uint64 serial, bool includeWaiting) const noexcept;
    AbilityHandle HandleOf(const AbilityGrant& grant) const noexcept;
    void Notify(AbilityEvent event, const AbilityGrant& grant) noexcept;
    void ReportGrant(const AbilityGrant& grant, const char* problem) const noexcept;
    // 소유 Actor의 what이 서로를 너무 깊이 부르면 Error를 남기고 CapacityExceeded다.
    Result<void> CheckDepth(const Nesting& nesting, const char* what) const noexcept;

    // 받을 능력을 만든다. 사본은 부른 쪽이 넣는다. 오류는 Give와 같다.
    Result<SharedPtr<AbilityGrant>> MakeGrant(AssetId asset, float level,
                                              const AbilityGrantOptions& options) noexcept;
    // 번호를 주고 목록에 넣는다. 반환: 번호. 오류: CapacityExceeded, 할당 실패.
    Result<uint64> QueueGrant(SharedPtr<AbilityGrant>&& grant) noexcept;
    // 빼지도, 빼기로 하지도 않은 능력인지다.
    bool IsKept(const AbilityGrant& grant) const noexcept;
    // 효과가 준 serial번 능력이 아직 있고 남을 것인지다. 효과가 거두어 끝나기를 기다리는 것이면
    // 남긴다.
    bool KeepGiven(uint64 serial) noexcept;

    Result<void> Queue(Change&& change) noexcept;
    void RunChanges() noexcept;
    void RunChange(const Change& change) noexcept;
    // grant의 미룬 시작이다. 없으면 null이다. 목록이 바뀔 때까지 쓴다.
    Change* FindWaitingStart(const AbilityGrant& grant) noexcept;
    // 미룬 일 하나가 스크립트가 돌아오기를 기다리는지다.
    bool ChangeWaits(usize index) const noexcept;
    // 지금 할 수 있는 첫 미룬 일의 번호다. 스크립트가 돌아오기를 기다리는 것은 건너뛴다. 없으면
    // 미룬 일의 수다.
    usize FindNextChange() const noexcept;
    // 끝난 능력을 빼거나 새 사본으로 바꾼다.
    void SettleEnded() noexcept;

    void StartReading(const SharedPtr<AbilityGrant>& grant) noexcept;
    void OnRead(uint64 serial, ErrorCode error) noexcept;
    void Prepare(const SharedPtr<AbilityGrant>& grant) noexcept;
    // 새 객체의 OnGranted를 부른다. 그동안 스스로를 시작시키면 이 함수가 끝난 뒤에 시작한다. 반환:
    // 능력이 아직 있는지다.
    bool TellGranted(const SharedPtr<AbilityGrant>& grant) noexcept;
    // grant의 사본을 대신할 새 사본을 찾아 grant에 적는다. 반환: 있는지다.
    bool FindNextTemplates(AbilityGrant& grant) const noexcept;
    // 적어 둔 새 사본으로 지금 바꿀 수 있는지다.
    static bool CanRenew(const AbilityGrant& grant) noexcept;
    // 적어 둔 새 사본으로 객체를 새로 만든다. 만들지 못하면 Error를 남기고 옛것으로 남는다.
    void Renew(const SharedPtr<AbilityGrant>& grant) noexcept;
    // 새 사본의 객체다. grant는 그대로 두고, 객체를 만들며 정해진 것은 version에 넣는다.
    struct GrantVersion;
    Result<SharedPtr<AbilityInstance>> MakeNext(AbilityGrant& grant,
                                                GrantVersion& version) noexcept;
    Result<void> ResolveClass(AbilityGrant& grant) noexcept;
    // 도는 것을 끝내고, OnRemoved를 부르고, 객체를 놓고, 목록에서 뺀다. 하는 가운데 다시 불러도
    // 한 번씩만 한다.
    void Retire(const SharedPtr<AbilityGrant>& grant) noexcept;

    Result<SharedPtr<AbilityInstance>> MakeInstance(AbilityGrant& grant) noexcept;
    // 정의의 parameters를 쓴 능력 객체다.
    Result<RootRef<Object>> MakeObject(AbilityGrant& grant, bool isScript) noexcept;
    // grant의 클래스를 다시 읽었으면 새것으로 바꾸고 links를 다시 잇는다.
    Result<void> RefreshClass(AbilityGrant& grant) noexcept;
    Result<void> LinkParameters(AbilityGrant& grant) noexcept;
    static Result<void> WriteParameters(World& world, const AbilityGrant& grant,
                                        ObjectHandle object) noexcept;
    void ReleaseInstance(AbilityInstance& instance) noexcept;
    // 객체의 함수를 부른다. 객체가 사라졌으면 부르지 않고 거짓이다.
    template <class Function>
    bool Call(AbilityInstance& instance, Function&& function) noexcept;

    Result<AbilityActivation> Activate(uint64 serial, const StartRequest& request) noexcept;
    Result<AbilityActivation> Start(const SharedPtr<AbilityGrant>& grant,
                                    const StartRequest& request) noexcept;
    // 지금 부르는 함수가 끝난 뒤에 시작한다. 이미 기다리는 시작이 있으면 그것으로 한다. 다만 까닭이
    // 사라져 하지 않을 수도 있는 시작이면 더 확실한 것으로 바꾼다(StartFirmness).
    Result<void> StartLater(const SharedPtr<AbilityGrant>& grant,
                            const StartRequest& request) noexcept;
    // 시작시키고, 오류면 Error로 남긴다. 반환: 시작했는지다.
    bool StartAndReport(const SharedPtr<AbilityGrant>& grant, const StartRequest& request) noexcept;
    // 미룬 시작이 얼마나 확실한지다. 클수록 확실하다. 누르고 있어야 하는 WhileHeld의 입력,
    // TagPresent, 나머지 순이다.
    static uint32 StartFirmness(const AbilityGrant& grant, AbilityStartCause cause) noexcept;
    // passive거나, TagPresent의 태그를 소유자가 이미 가진 능력이면 시작시킨다.
    void StartSelf(const SharedPtr<AbilityGrant>& grant) noexcept;
    void StartByTag(const SharedPtr<AbilityGrant>& grant, const Trigger& trigger) noexcept;
    // TagPresent의 태그 가운데 소유자가 가졌다고 알린 첫째다. 없으면 비었다.
    tags::TagId PresentTag(const AbilityGrant& grant) const noexcept;
    Result<void> CheckInputTag(tags::TagId tag) const noexcept;
    // tag를 듣는 능력의 눌림을 바꾸고 DeliverInput을 부른다.
    void ChangeInput(tags::TagId tag, bool pressed) noexcept;
    // 눌림이 바뀐 능력을 시작하거나 그 능력에 알린다.
    void DeliverInput() noexcept;
    // 도는 객체마다 지금의 눌림을 알린다.
    void SignalInput(const SharedPtr<AbilityGrant>& grant) noexcept;
    static bool StartsOnPress(const AbilityGrant& grant) noexcept;
    static bool StartsWhileHeld(const AbilityGrant& grant) noexcept;
    // 도는 것을 취소한다. SetCancelable(false)면 그대로다.
    void CancelGrant(AbilityGrant& grant) noexcept;
    Result<void> CheckEvent(const AbilityEventData& event) const noexcept;
    AbilityFailure CheckState(const AbilityGrant& grant) const noexcept;
    // 준비된 grant가 이미 돌고 있어 또 시작하지 못하는지다.
    static bool BlocksItself(const AbilityGrant& grant) noexcept;
    // 이 시작을 지금 부르는 함수가 끝난 뒤로 미뤄야 하는지다.
    bool MustWait(const AbilityGrant& grant) const noexcept;
    static AbilityFailure CheckRequirements(const tags::ResolvedTagRequirements& requirements,
                                            const tags::TagIdSet& tags) noexcept;
    AbilityFailure CheckTags(const AbilityGrant& grant, const StartRequest& request) const noexcept;
    // 이벤트의 양쪽 태그가 정의의 source와 target에 맞는지다.
    AbilityFailure CheckEventTags(const AbilityDefinitionTemplate& data,
                                  const AbilityEventData& event) const noexcept;
    // actor가 지금 가진 태그가 맞는지다. 태그를 가질 수 없는 것이면 태그가 없는 것이다.
    AbilityFailure CheckActorTags(const tags::ResolvedTagRequirements& requirements,
                                  ObjectHandle actor) const noexcept;
    // CheckState 뒤의 조건을 차례로 본다: 재사용 대기, 비용, 태그, CanActivate. 능력이 거절했으면
    // reasons에 까닭의 태그를 모두 적는다. report면 비용을 셈하지 못한 까닭을 로그에 남긴다. 오류:
    // 능력이 빠졌으면 NotFound, 할당 실패.
    Result<AbilityFailure> CheckConditions(const AbilityGrant& grant, const StartRequest& request,
                                           AbilityActivationReasons& reasons, bool report) noexcept;
    // CanActivate에 묻는다.
    Result<AbilityFailure> Ask(const AbilityGrant& grant, const AbilityEventData* event,
                               AbilityActivationReasons& reasons) noexcept;
    Result<SharedPtr<AbilityInstance>> InstanceToRun(const SharedPtr<AbilityGrant>& grant) noexcept;
    Result<AbilityActivation> Run(const SharedPtr<AbilityGrant>& grant,
                                  const SharedPtr<AbilityInstance>& instance,
                                  const StartRequest& request) noexcept;
    AbilityActivation Refuse(const AbilityGrant& grant, AbilityStartCause cause,
                             AbilityFailure failure) noexcept;
    AbilityActivation Refuse(const AbilityGrant& grant, AbilityStartCause cause,
                             AbilityFailure failure, Span<const tags::TagId> reasons) noexcept;
    // 도는 능력을 SetCancelable과 상관없이 끝낸다. 돌고 있지 않으면 아무 일도 하지 않는다.
    void EndNow(const SharedPtr<AbilityInstance>& instance, bool cancelled) noexcept;
    // 끝나는 능력의 task를 모두 끝내고 OnEnd를 부른다. 이미 했으면 아무 일도 하지 않는다.
    void TellEnd(const SharedPtr<AbilityInstance>& instance) noexcept;
    // 나중에 시작한 것부터 끝낸다. 하는 가운데 새 task는 시작하지 않는다.
    static void EndTasks(AbilityInstance& instance) noexcept;
    // --- Sparks 능력(AbilityListScripts.cpp) ---

    // instance를 this로 기다리는 스크립트 실행을 취소한다. 지금 도는 조각은 그대로다.
    void CancelScriptWaits(const AbilityInstance& instance) noexcept;
    // 스크립트 안에서 끝난 instance다. 스크립트가 모두 돌아오면 한 번 더 취소하고, 그때까지 다시
    // 시작하지 않는다.
    void SettleEndedScript(const SharedPtr<AbilityInstance>& instance) noexcept;
    // 도는 스크립트가 모두 돌아올 때까지 instance를 다시 시작하지 않는다. 돌고 있지 않으면 아무
    // 일도 하지 않는다. 오류: 할당 실패.
    Result<void> WaitForScripts(const SharedPtr<AbilityInstance>& instance) noexcept;
    // 도는 스크립트가 모두 돌아왔다. context는 AbilityWorldState다.
    static void OnScriptsReturned(void* context) noexcept;

    // OnEnd를 부른 뒤의 정리다. 이미 했으면 아무 일도 하지 않는다.
    void FinishEnd(const SharedPtr<AbilityInstance>& instance) noexcept;

    struct Running {
        SharedPtr<AbilityInstance> instance{};
        uint64 run = 0;
    };

    Result<void> CollectRunning(const AbilityGrant& grant, Array<Running>& out) const noexcept;
    Result<void> CollectRunning(const tags::TagIdSet* with, const tags::TagIdSet* without,
                                uint64 ignored, Array<Running>& out) const noexcept;
    // CollectRunning이 고를 능력 가운데 받기를 기다리는 것이 받자마자 스스로 시작하지 않게 한다.
    void CancelWaitingGrants(const tags::TagIdSet* with, const tags::TagIdSet* without) noexcept;
    // 고른 것 가운데 아직 그 시작으로 도는 것을 취소한다.
    uint32 CancelAll(const Array<Running>& running) noexcept;

    Result<void> HoldTags(AbilityInstance& instance,
                          const AbilityDefinitionTemplate& data) noexcept;
    Result<void> HoldBlocks(AbilityInstance& instance,
                            const AbilityDefinitionTemplate& data) noexcept;
    void ReleaseBlocks(AbilityInstance& instance, const AbilityDefinitionTemplate& data) noexcept;
    void ReleaseHolds(AbilityInstance& instance) noexcept;

    using PreparePrice = Result<void> (Ability::*)(AbilityEffectSpec&) const noexcept;

    // grant의 문맥과 태그를 담은 적용 값이다. effect는 그 사본 안의 번호다.
    Result<AbilityEffectSpec> MakeSpec(const AbilityGrant& grant, uint32 effect) noexcept;
    // 비용이나 대기의 적용 값을 만들고 instance의 객체가 고치게 한다. 오류: prepare의 오류,
    // 컴포넌트가 떠났으면 NotReady, 객체를 놓았으면 Destroyed, 할당 실패.
    Result<AbilityEffectSpec> MakePrice(const AbilityGrant& grant, AbilityInstance& instance,
                                        uint32 effect, PreparePrice prepare) noexcept;
    bool IsCoolingDown(const AbilityGrant& grant) const noexcept;
    // 크기를 셈한 비용을 지금 값에서 낼 수 있는지다. 비용의 수치가 없으면 거짓이다.
    bool Covers(const EffectSpecState& cost) const noexcept;
    // 크기를 셈하고 Covers를 본다. 셈하지 못하면 거짓이고, report면 까닭을 로그에 남긴다. 오류:
    // 컴포넌트가 떠났으면 NotReady, 할당 실패.
    Result<bool> CanPay(EffectSpecState& cost, bool report) noexcept;
    // 효과로 적을 수 없는 비용을 낼 수 있는지 객체에 묻는다. 오류는 MakePrice와 같다.
    Result<bool> CanPayExtra(AbilityInstance& instance) noexcept;
    // 시작하기 전에 대기와 비용을 본다.
    Result<AbilityFailure> CheckPrices(const AbilityGrant& grant, bool report) noexcept;
    Result<AbilityFailure> Pay(const AbilityGrant& grant, AbilityInstance& instance,
                               Payment payment) noexcept;
    // 지금 적용하면 받을 적용 값을 out에 만든다. 반환: 받을 것인지다. 거짓이면 out은 쓰지 않는다.
    Result<bool> AskCooldown(const AbilityGrant& grant, AbilityInstance& instance,
                             Optional<AbilityEffectSpec>& out) noexcept;
    Result<bool> AskCost(const AbilityGrant& grant, AbilityInstance& instance,
                         Optional<AbilityEffectSpec>& out) noexcept;
    Result<bool> Rehearse(AbilityEffectSpec&& spec, Optional<AbilityEffectSpec>& out) noexcept;
    // 다시 셈해 낼 수 있으면 낸다. cost는 효과로 적은 비용이다. 반환: 냈는지다. 오류: 객체를
    // 놓았으면 Destroyed, 바탕값에 쓰지 못했으면 DependencyFailed, 나머지는 CanPay와 같다.
    Result<bool> PayCost(AbilityInstance& instance, Optional<AbilityEffectSpec>& cost) noexcept;
    void TakeBackCooldown(const AbilityGrant& grant, const AbilityEffectHandle& cooldown,
                          uint32 stacks) noexcept;

    AbilitySystemState& owner_;
    SharedPtr<AbilityWorldState> world_;
    Allocator* allocator_;
    // 컴포넌트가 사라진 뒤에 끝나는 함수도 알림을 만들므로 따로 갖는다.
    ObjectHandle component_{};
    // 막은 태그다. 태그 사전이 없으면 비었다.
    Optional<TagCountMap> blocks_;
    InputTagCounts pressedInputs_;
    InputTagCounts blockedInputs_;
    // 받은 순서다.
    Array<SharedPtr<AbilityGrant>> grants_;
    Array<Change> changes_;
    uint64 lastSerial_ = 0;
    uint64 lastRun_ = 0;
    uint32 locks_ = 0;
    bool begun_ = false;
    bool inhibited_ = false;
    // 끝나서 빼거나 새 사본으로 바꿔야 할 능력이 있다.
    bool hasEnded_ = false;
    // 미룬 일이 한도를 넘었다. 이번 처리가 끝날 때까지 새로 미루지 않는다.
    bool exhausted_ = false;
    bool closed_ = false;
};

} // namespace detail

} // namespace rocks
