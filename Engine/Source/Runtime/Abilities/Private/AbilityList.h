#pragma once

#include "AbilityGrant.h"
#include "AbilityInstance.h"
#include "AbilityWorldState.h"
#include "TagCountMap.h"

#include <Abilities/AbilityActivation.h>
#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityGrantOptions.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityRemoval.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Tags/TagIdSet.h>
#include <World/WorldTypes.h>

namespace rocks::detail {

class AbilitySystemState;

// 컴포넌트가 받은 능력들과 도는 능력이다(Docs/Design/Abilities 6장).
//
// 능력을 부르는 동안에는 목록이 잠긴다. 그동안 온 부여와 회수, 스스로 다시 시작하기는 가장 바깥의
// 부르기가 끝난 뒤 온 순서대로 한다. 다른 능력의 시작과 끝은 미루지 않는다.
class AbilityList {
public:
    // 잠금 하나가 풀릴 때 하는 미룬 일의 한도다. 넘으면 능력들이 서로를 끝없이 주는 것이다.
    static constexpr uint32 MaxChanges = 1024;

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

    // 컴포넌트가 시작했다. 이때부터 스스로 시작하는 능력을 시작시킨다.
    void Begin() noexcept;

    // --- 시작과 끝 ---

    // 오류: NotReady, 없거나 빼기로 한 번호면 NotFound, 계산 안이면 Busy, 능력 객체를 만들거나
    // 태그를 걸지 못하면 그 오류.
    Result<AbilityActivation> Activate(uint64 serial) noexcept;
    // asset으로 받은 것 가운데 첫째다.
    Result<AbilityActivation> ActivateDefinition(AssetId asset) noexcept;
    // tags를 모두 가진 능력을 받은 순서로 시작한다. tags가 비었으면 아무것도 고르지 않는다. 반환:
    // 시작한 수. 오류: NotReady, Busy, 할당 실패. 하나가 오류여도 나머지는 시작한다. 그 오류는
    // Error로 남긴다.
    Result<uint32> ActivateByTags(const tags::TagIdSet& tags) noexcept;

    // 도는 것을 취소한다. 반환: 취소한 수. 오류: NotReady, NotFound, Busy, 할당 실패.
    Result<uint32> Cancel(uint64 serial) noexcept;
    // with 가운데 하나를 가졌고 without은 하나도 없는 능력을 취소한다. null이면 보지 않는다.
    // ignored번 능력은 그대로 둔다. 모두 고른 뒤에 취소한다.
    Result<uint32> CancelMatching(const tags::TagIdSet* with, const tags::TagIdSet* without,
                                  uint64 ignored) noexcept;

    // 능력이 자신을 부르는 것이다. Ability의 계약과 같다.
    Result<void> End(AbilityInstance& instance, bool cancelled) noexcept;
    Result<void> SetCancelable(AbilityInstance& instance, bool cancelable) noexcept;
    Result<void> SetBlocking(AbilityInstance& instance, bool blocking) noexcept;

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

    // tags 가운데 하나라도 막혔는지다.
    bool IsBlocked(const tags::TagIdSet& tags) const noexcept;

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

    struct Change {
        enum class Kind : uint8 {
            Give,
            Remove,
            Start
        };

        Kind kind = Kind::Give;
        AbilityRemoval how = AbilityRemoval::Cancel;
        SharedPtr<AbilityGrant> grant{};
    };

    // 목록을 잠근다. 가장 바깥의 것이 사라질 때 미룬 일을 한다.
    class Lock;
    // 이 객체를 시작하거나 끝내는 동안 둔다.
    class Using;
    // 능력들이 서로를 시작하는 깊이를 센다. 효과의 적용과 함께 센다.
    class Nesting;

    Result<void> CheckUse() const noexcept;
    // 막기를 바꿔도 되는지다. 떠나는 동안에도 된다.
    Result<void> CheckBlocks() const noexcept;
    SharedPtr<AbilityGrant> FindShared(uint64 serial, bool includeWaiting) const noexcept;
    AbilityHandle HandleOf(const AbilityGrant& grant) const noexcept;
    void Notify(AbilityEvent event, const AbilityGrant& grant) noexcept;
    void ReportGrant(const AbilityGrant& grant, const char* problem) const noexcept;

    Result<void> Queue(Change&& change) noexcept;
    void RunChanges() noexcept;
    void RunChange(const Change& change) noexcept;
    void RemoveEnded() noexcept;

    void StartReading(const SharedPtr<AbilityGrant>& grant) noexcept;
    void OnRead(uint64 serial, ErrorCode error) noexcept;
    void Prepare(const SharedPtr<AbilityGrant>& grant) noexcept;
    Result<void> ResolveClass(AbilityGrant& grant) noexcept;
    // 도는 것을 끝내고, OnRemoved를 부르고, 객체를 놓고, 목록에서 뺀다. 하는 가운데 다시 불러도
    // 한 번씩만 한다.
    void Retire(const SharedPtr<AbilityGrant>& grant) noexcept;

    Result<SharedPtr<AbilityInstance>> MakeInstance(AbilityGrant& grant) noexcept;
    Result<void> FillInstance(const AbilityGrant& grant, AbilityInstance& instance) noexcept;
    void ReleaseInstance(AbilityInstance& instance) noexcept;
    // 객체의 함수를 부른다. 객체가 사라졌으면 부르지 않고 거짓이다.
    template <class Function>
    bool Call(AbilityInstance& instance, Function&& function) noexcept;

    Result<AbilityActivation> Start(const SharedPtr<AbilityGrant>& grant) noexcept;
    // 시작시키고, 오류면 Error로 남긴다.
    void StartAndReport(const SharedPtr<AbilityGrant>& grant) noexcept;
    // 스스로 시작하는 능력이면 시작시킨다.
    void StartPassive(const SharedPtr<AbilityGrant>& grant) noexcept;
    AbilityFailure CheckState(const AbilityGrant& grant) const noexcept;
    // 이 시작을 지금 부르는 함수가 끝난 뒤로 미뤄야 하는지다.
    bool MustWait(const AbilityGrant& grant) const noexcept;
    AbilityFailure CheckTags(const AbilityGrant& grant) const noexcept;
    // CanActivate에 묻는다. 반환: 시작해도 되면 비었고, 아니면 알린 거절이다.
    Result<Optional<AbilityActivation>> Ask(const SharedPtr<AbilityGrant>& grant) noexcept;
    Result<SharedPtr<AbilityInstance>> InstanceToRun(const SharedPtr<AbilityGrant>& grant) noexcept;
    Result<AbilityActivation> Run(const SharedPtr<AbilityGrant>& grant,
                                  const SharedPtr<AbilityInstance>& instance) noexcept;
    AbilityActivation Refuse(const AbilityGrant& grant, AbilityFailure failure) noexcept;
    AbilityActivation Refuse(const AbilityGrant& grant, AbilityFailure failure,
                             Span<const tags::TagId> reasons) noexcept;
    // 도는 능력을 SetCancelable과 상관없이 끝낸다. 돌고 있지 않으면 아무 일도 하지 않는다.
    void EndNow(const SharedPtr<AbilityInstance>& instance, bool cancelled) noexcept;
    // OnEnd를 부른 뒤의 정리다. 이미 했으면 아무 일도 하지 않는다.
    void FinishEnd(const SharedPtr<AbilityInstance>& instance) noexcept;

    struct Running {
        SharedPtr<AbilityInstance> instance{};
        uint64 run = 0;
    };

    Result<void> CollectRunning(const AbilityGrant& grant, Array<Running>& out) const noexcept;
    Result<void> CollectRunning(const tags::TagIdSet* with, const tags::TagIdSet* without,
                                uint64 ignored, Array<Running>& out) const noexcept;
    // 고른 것 가운데 아직 그 시작으로 도는 것을 취소한다.
    uint32 CancelAll(const Array<Running>& running) noexcept;

    Result<void> HoldTags(AbilityInstance& instance,
                          const AbilityDefinitionTemplate& data) noexcept;
    Result<void> HoldBlocks(AbilityInstance& instance,
                            const AbilityDefinitionTemplate& data) noexcept;
    void ReleaseBlocks(AbilityInstance& instance, const AbilityDefinitionTemplate& data) noexcept;
    void ReleaseHolds(AbilityInstance& instance) noexcept;

    AbilitySystemState& owner_;
    SharedPtr<AbilityWorldState> world_;
    Allocator* allocator_;
    // 컴포넌트가 사라진 뒤에 끝나는 함수도 알림을 만들므로 따로 갖는다.
    ObjectHandle component_{};
    // 막은 태그다. 태그 사전이 없으면 비었다.
    Optional<TagCountMap> blocks_;
    // 받은 순서다.
    Array<SharedPtr<AbilityGrant>> grants_;
    Array<Change> changes_;
    uint64 lastSerial_ = 0;
    uint64 lastRun_ = 0;
    uint32 locks_ = 0;
    bool begun_ = false;
    bool inhibited_ = false;
    // 끝나서 빼야 할 능력이 있다.
    bool hasEnded_ = false;
    // 미룬 일이 한도를 넘었다. 이번 처리가 끝날 때까지 새로 미루지 않는다.
    bool exhausted_ = false;
    bool closed_ = false;
};

} // namespace rocks::detail
