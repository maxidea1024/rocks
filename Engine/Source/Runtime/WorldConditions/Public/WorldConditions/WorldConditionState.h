#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <WorldConditions/WorldConditionTemplate.h>

namespace rocks {

class WorldConditionContext;
class WorldConditionStateMemory;

// 식 하나를 쓰는 곳 하나의 상태다(UE FWorldConditionQueryState — Docs/Design/SmartObject 2.5절):
// 조건별 캐시와 상태 memory. 이동만 된다.
//
// 사용 예:
//   WorldConditionState state(allocator);
//   if (auto made = state.Initialize(query); !made) { return made; }
//   state.Activate(context);              // Persistent 값만 있어도 된다
//   if (state.IsTrue(context)) { ... }    // 되풀이해서 부른다
//   state.Deactivate(context);
//
// 조건의 콜백 안에서 같은 상태의 함수를 부르면 Error 뒤 아무것도 하지 않는다(거짓, Initialize는
// Busy). 콜백이 상태를 없애도 안전하다: 활성화하던 중이면 활성화한 조건을 거꾸로 비활성화하고
// 거짓이다. 콜백이 같은 문맥으로 다른 상태를 평가해도 된다.
// 스레드: 한 스레드에서만 부른다.
class ROCKS_WORLDCONDITIONS_API WorldConditionState {
public:
    explicit WorldConditionState(Allocator& allocator) noexcept;
    WorldConditionState(WorldConditionState&& other) noexcept;
    WorldConditionState& operator=(WorldConditionState&& other) noexcept;
    WorldConditionState(const WorldConditionState&) = delete;
    WorldConditionState& operator=(const WorldConditionState&) = delete;

    // 활성인 채 없어지면 Error다: 조건이 구독을 풀지 못했다. memory는 푼다.
    ~WorldConditionState() noexcept;

    // query의 상태를 만든다. 앞 상태는 버린다. 오류: 활성이거나 콜백 안이면 Error 뒤 Busy,
    // query가 비었으면 InvalidArgument, 할당 실패(앞 상태가 그대로 남는다).
    Result<void> Initialize(SharedPtr<const WorldConditionTemplate> query) noexcept;

    // 조건을 순서대로 활성화한다. 이미 활성이면 참이다. 하나라도 거짓이면 앞에서 성공한 조건을
    // 거꾸로 비활성화하고 거짓이다. 그 뒤 다시 부를 수 있다(SMOD5).
    bool Activate(WorldConditionContext& context) noexcept;

    // 식의 답이다. 빈 식은 활성이 아니어도 참이다. 그 밖에는 활성이 아니면 Error 뒤 거짓이다.
    bool IsTrue(WorldConditionContext& context) noexcept;

    // 활성인 조건을 거꾸로 비활성화하고 캐시를 지운다. 활성이 아니면 아무것도 하지 않는다.
    // 비활성화하는 동안 IsActive는 이미 거짓이다.
    void Deactivate(WorldConditionContext& context) noexcept;

    bool IsInitialized() const noexcept {
        return query_.Get() != nullptr;
    }

    bool IsActive() const noexcept;

private:
    class CallScope;

    bool RefuseReentry(const char* operation) const noexcept;
    bool RefuseLayout(const WorldConditionContext& context, const char* operation) const noexcept;
    void Release() noexcept;

    Allocator* allocator_;
    SharedPtr<const WorldConditionTemplate> query_;
    // 빈 식이면 비어 있다. 콜백 동안에는 지역 사본도 쥔다.
    SharedPtr<WorldConditionStateMemory> memory_;
    // 빈 식의 활성 여부다(그 밖에는 memory가 가진다).
    bool emptyActive_ = false;
};

} // namespace rocks
