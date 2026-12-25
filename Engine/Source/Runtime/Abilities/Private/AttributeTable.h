#pragma once

#include "AttributeAggregate.h"
#include "AttributeNode.h"
#include "AttributeSetRecord.h"
#include "AttributeSolver.h"
#include "ParkedAttributeSet.h"

#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeChange.h>
#include <Abilities/AttributeExecution.h>
#include <Abilities/AttributeInitial.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilitySystemComponent;
class AttributeSet;

namespace detail {

class AbilitySystemState;

// 컴포넌트의 수치 전부다. 값의 정본이고, AttributeSet의 필드는 그 사본이다(Docs/Design/Abilities
// ABD5).
class ROCKS_ABILITIES_API AttributeTable {
public:
    // hook 안에서 바탕값을 바꾸고 그 hook이 또 바꾸는 깊이의 한도다.
    static constexpr uint32 MaxHookDepth = 16;

    AttributeTable(AbilitySystemState& owner, AbilitySystemComponent& component,
                   Allocator& allocator) noexcept;

    AbilitySystemState& Owner() const noexcept {
        return owner_;
    }

    AbilitySystemComponent& Component() const noexcept {
        return component_;
    }

    // --- 묶음 ---

    // type의 묶음을 만들어 붙인다. initial의 값을 모두 적은 뒤에 자른다. 그래서 체력을 최대
    // 체력보다 먼저 적어도 된다. 없는 이름은 Error 뒤 건너뛴다. 오류는
    // AbilitySystemComponent::AddAttributeSet과 같다.
    Result<ObjectHandle> AddSet(TypeId type, Span<const AttributeInitial> initial) noexcept;
    Result<void> RemoveSet(TypeId type) noexcept;
    // type이나 그 파생 클래스의 묶음이다. 없으면 null이다.
    ObjectHandle FindSet(TypeId type) const noexcept;
    // 클래스가 바로 type인 묶음이 있는지다. 파생 클래스는 보지 않는다.
    bool HasExactSet(TypeId type) const noexcept;
    // type의 묶음을 붙이지 못하게 하는, 붙어 있는 묶음들을 out 뒤에 더한다. 같거나 상속으로 이어진
    // 클래스와, 같은 기반의 수치를 가진 클래스다. 없는 클래스면 더하지 않는다. 오류: 할당 실패.
    Result<void> FindConflicts(TypeId type, Array<ObjectHandle>& out) const noexcept;

    // 묶음 object를 잠깐 내려 둔다. 떼는 것과 같지만 객체는 남아 UnparkAll이 그대로 되돌린다. 오류:
    // 붙어 있지 않으면 NotFound, 할당 실패. 실패하면 바뀐 것이 없다.
    Result<void> Park(ObjectHandle object) noexcept;
    // 내려 둔 묶음을 모두 다시 붙인다. 겹치는 묶음은 부르는 쪽이 먼저 뗀다. 할당하지 못해 다시 세지
    // 못한 수치는 다음에 센다.
    void UnparkAll() noexcept;
    // 내려 둔 묶음을 모두 버린다.
    void DiscardParked() noexcept;

    // 컴포넌트가 World를 떠난다. 묶음과 수치를 모두 놓는다.
    void Close() noexcept;

    // 스크립트를 다시 읽어 set의 클래스가 바뀌었으면 이름을 새 클래스에서 다시 읽는다. 같은 필드의
    // 이름만 바뀐 수치는 새 이름으로 찾는다. 바뀐 것이 없으면 아무 일도 하지 않는다.
    void Refresh(AttributeSetRecord& set) noexcept;

    // --- 값 ---

    // 값이 있는 수치다. 묶음이 없으면 null이다.
    const AttributeNode* Find(const AttributeKey& key) const noexcept;
    // 값이 있는 수치를 함께 갖는다. 컴포넌트가 떠난 뒤에도 마지막 값을 읽을 수 있다. 묶음이 없으면
    // null이다.
    SharedPtr<AttributeNode> Share(const AttributeKey& key) const noexcept;
    // 값이 없어도 변경과 의존을 붙일 수 있는 자리다. 오류: 할당 실패.
    Result<AttributeNode*> FindOrAdd(const AttributeKey& key) noexcept;
    Result<void> SetBase(const AttributeKey& key, float value) noexcept;
    Result<void> Apply(const AttributeKey& key, AttributeOp op, float magnitude) noexcept;

    // 붙은 순서의 묶음이다.
    Span<const UniquePtr<AttributeSetRecord>> Sets() const noexcept {
        return sets_.View();
    }

    // 값이 있는 수치마다 붙은 순서로 visit(node)를 부른다. 반환이 실패면 멈추고 그것을 돌려준다.
    template <class Visit>
    Result<void> ForEachValue(const Visit& visit) const noexcept {
        for (const SharedPtr<AttributeNode>& node : nodes_) {
            if (!node->HasValue()) {
                continue;
            }

            if (auto visited = visit(static_cast<const AttributeNode&>(*node)); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // --- 저장한 상태로 바꾸기(10.3절) ---

    // 바탕값을 그대로 적는다. 자르지도 세지도 않는다. value는 유한해야 한다. 반환: 그 수치가
    // 있는지다.
    bool RestoreBase(const AttributeKey& key, float value) noexcept;

    // 모든 수치를 다시 센다. 알림은 보내지 않는다. 다른 컴포넌트의 알림도 부르는 쪽의 일이 끝난
    // 뒤로 미룬다. 오류: SettleRestored와 같다.
    Result<void> EvaluateRestored() noexcept {
        return EvaluateSet(nullptr);
    }

    // 모든 수치를 다시 세고, 더 잘리는 것이 없을 때까지 바탕값을 ClampBase로 자른다. 반환: 자른
    // 수치의 수다. 오류: 할당 실패, 다른 까닭으로 묶음의 필드에 적지 못하면 DependencyFailed(까닭은
    // 로그에 있다).
    Result<uint32> SettleRestored() noexcept;

    // 알림을 기다리는 수치의 지금 값을 돌아온 값으로 적는다(AttributeNode::restored).
    void MarkRestored() noexcept;

    // --- 살아 있는 변경 ---

    // 효과의 변경 하나를 바탕값에 한다(4.2절): CanExecute → ClampBase → 쓰기 → OnEffectExecuted.
    // 수치가 없거나 CanExecute가 막았으면 거짓이다. 오류: 쓰지 못했다. 까닭은 로그에 있다. 함께
    // 다시 센 다른 컴포넌트를 others 뒤에 더한다. 효과의 변경을 모두 한 뒤에 FlushWith를 부른다.
    Result<bool> Execute(AttributeExecution& execution, const AttributeCause& cause,
                         Array<SharedPtr<AbilitySystemState>>& others) noexcept;

    // 이 컴포넌트와 함께 다시 센 others의 알림을 보낸다.
    void FlushWith(const Array<SharedPtr<AbilitySystemState>>& others) noexcept;

    // 아래 넷은 수치를 dirty로 적기만 한다. 여럿을 바꾼 뒤 Settle을 한 번 부른다.
    // before는 AttributeAggregate::Add와 같다.
    Result<uint64> AddContribution(AttributeNode& node,
                                   const AttributeAggregate::Contribution& contribution,
                                   uint64 before = 0) noexcept;
    void RemoveContribution(AttributeNode& node, uint64 id) noexcept;
    void UpdateContribution(AttributeNode& node, uint64 id, float magnitude, bool active) noexcept;
    void SetContributionActive(AttributeNode& node, uint64 id, bool active) noexcept;

    // dirty 수치와 거기서 이어지는 것을 다시 세고 알림을 보낸다. 오류: 할당 실패(다음에 다시
    // 센다), 다시 세는 가운데면 Busy.
    Result<void> Settle() noexcept;

    // --- AttributeSolver와 AbilitySystemState가 부른다 ---

    // node의 지금 값을 다시 세어 묶음의 필드에도 적는다. 실패하면 Error를 남기고 앞의 값을
    // 지킨다.
    // 필드에 적지 못한 수치는 dirty로 남아 다음에 다시 센다.
    void Evaluate(AttributeNode& node) noexcept;

    // 묶음의 hook이나 다시 세기 안인지다.
    bool IsInHook() const noexcept {
        return hookDepth_ != 0 || AttributeSolver::IsSolving();
    }

    // `HealthSet.health` 꼴의 이름이다.
    Result<void> DescribeAttribute(const AttributeNode& node,
                                   StringBuilderBase& out) const noexcept;

    // 지금 값이 바뀐 다음 수치다. 없으면 null이다. change에 알릴 것을 적는다.
    AttributeNode* PopChanged(AttributeChange& change) noexcept;
    // 묶음의 OnCurrentChanged를 부른다. 저장한 상태에서 돌아온 값이면 거기서 더 바뀐 것만 알린다.
    void NotifyCurrentChanged(AttributeNode& node, float old, float now) noexcept;

private:
    template <class Function>
    bool CallSet(const AttributeSetRecord& set, Function&& function) noexcept;
    Result<void> CheckAttachable(const TypeLease& type) const noexcept;
    // 붙어 있는 set과 type을 함께 붙일 수 없는지다.
    bool Conflicts(const AttributeSetRecord& set, const TypeLease& type) const noexcept;
    // set의 클래스로 객체를 만든다. 오류: 스크립트를 쓰지 못하는 World의 Sparks 클래스면
    // Unsupported나 NotReady, 스크립트의 오류, 할당 실패.
    Result<RootRef<Object>> MakeObject(const AttributeSetRecord& set) noexcept;
    // 컴포넌트가 object를 갖고 set에 적는다. 갖지 못하면 없앤다. 오류: 할당 실패.
    Result<void> HoldObject(AttributeSetRecord& set, ObjectHandle object) noexcept;
    // 객체를 가진 record의 수치를 잇고 센다. 실패하면 객체까지 놓는다.
    Result<void> AttachSet(UniquePtr<AttributeSetRecord> record,
                           Span<const AttributeInitial> initial) noexcept;
    Result<void> AttachFields(AttributeSetRecord& set) noexcept;
    // World에 등록한 처음 값을 적는다(11.2.2절). 기반 클래스의 것이 먼저다. 오류: 할당 실패.
    Result<void> ApplyDefaults(const AttributeSetRecord& set) noexcept;
    void ApplyInitial(const AttributeSetRecord& set, Span<const AttributeInitial> initial) noexcept;
    // 처음 값을 묶음의 필드에 모두 적는다. 자르는 hook이 다른 수치를 읽으므로 자르기 전에 부른다.
    Result<void> WriteInitial(const AttributeSetRecord& set) noexcept;
    // 처음 값을 자르고 센다. 오류: SettleRestored와 같다.
    Result<void> SettleInitial(const AttributeSetRecord& set) noexcept;
    // node가 set의 수치인지다. set이 null이면 어느 묶음이든 참이다.
    static bool IsIn(const AttributeNode& node, const AttributeSetRecord* set) noexcept {
        return node.HasValue() && (set == nullptr || node.set == set);
    }

    // 묶음의 지금 값이 더 바뀌지 않을 때까지 센다. ClampCurrent가 다른 수치를 읽으므로 한 번으로는
    // 모자랄 수 있다. set이 null이면 모든 묶음이다.
    Result<void> EvaluateSet(const AttributeSetRecord* set) noexcept;
    // 바탕값을 ClampBase로 한 번씩 자른다. set이 null이면 모든 묶음이다. 반환: 바뀐 것이 있는지다.
    bool ClampOnce(const AttributeSetRecord* set) noexcept;
    // 더 잘리는 것이 없을 때까지 자르고 다시 센다. 최대 체력이 잘리면 그것을 읽는 체력도 다시
    // 잘라야 한다. EvaluateSet을 부른 뒤에 부른다. 반환: 자른 수치의 수다. 오류: EvaluateSet과
    // 같다.
    Result<uint32> ClampSettled(const AttributeSetRecord* set) noexcept;
    // ClampBase가 유한하지 않은 값을 돌려줬다고 알린다.
    void ReportClampBase(const AttributeNode& node) const noexcept;
    // cause는 바꾸는 효과다. 코드가 바꾸면 null이다.
    Result<void> WriteBase(AttributeNode& node, float value, const AttributeCause* cause,
                           Array<SharedPtr<AbilitySystemState>>& others) noexcept;
    // 바탕값을 바꿀 hook이 너무 깊으면 Error를 남기고 거짓이다.
    bool CheckHookDepth(const AttributeNode& node) const noexcept;
    void DetachFields(const AttributeSetRecord& set) noexcept;
    void ReleaseObject(const AttributeSetRecord& set) noexcept;
    Result<void> SolveDirty(Array<SharedPtr<AbilitySystemState>>& others) noexcept;
    Result<void> WriteField(const AttributeNode& node, const AttributeValue& value) noexcept;
    void MarkPending(AttributeNode& node) noexcept;

    AbilitySystemState& owner_;
    AbilitySystemComponent& component_;
    Allocator* allocator_;
    Array<UniquePtr<AttributeSetRecord>> sets_;
    Array<ParkedAttributeSet> parked_;
    Array<SharedPtr<AttributeNode>> nodes_;
    HashMap<AttributeKey, AttributeNode*> index_;
    AttributeSolver solver_;
    // 다시 셀 첫 수치들이다. 자리는 수치를 더할 때 잡아 둔다.
    Array<AttributeNode*> dirty_;
    AttributeNode* firstPending_ = nullptr;
    AttributeNode* lastPending_ = nullptr;
    uint32 hookDepth_ = 0;
    // 묶음의 필드에 마지막으로 적지 못한 까닭이다.
    ErrorCode writeError_ = ErrorCode::None;
};

} // namespace detail
} // namespace rocks
