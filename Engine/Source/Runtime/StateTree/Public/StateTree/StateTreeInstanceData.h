#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 실행 상태다(UE FStateTreeInstanceData — Docs/Design/StateTree 3.8절). 컴포넌트가
// 가진다. SR1a는 만들기·소멸과 전역 자리만 둔다 — 활성 자리·활성 상태·frame·완료 상태는 SR1b가
// 더한다. 자리 값은 StateTreeDataHandle로 접근한다.
//
// 사용 예:
//   StateTreeInstanceData data(allocator);
//   if (auto made = data.Initialize(templ); !made) { return made; }
//   auto* value = static_cast<MyInstance*>(data.GetMutable(node.InstanceDataHandle()));
//
// 스레드: 가진 쪽 스레드 전용이다.
class ROCKS_STATETREE_API StateTreeInstanceData {
public:
    explicit StateTreeInstanceData(Allocator& allocator) noexcept;
    ~StateTreeInstanceData() noexcept;
    StateTreeInstanceData(const StateTreeInstanceData&) = delete;
    StateTreeInstanceData& operator=(const StateTreeInstanceData&) = delete;

    // templ의 전역 자리를 기본값 복사로 만든다(앞 상태는 먼저 Reset한다). 오류: 빈 templ
    // InvalidArgument, 복사·할당 오류(실패하면 만든 것을 소멸하고 빈 상태로 남는다).
    Result<void> Initialize(SharedPtr<const StateTreeTemplate> templ) noexcept;

    // 모든 자리를 소멸하고 template을 놓는다.
    void Reset() noexcept;

    const StateTreeTemplate* Template() const noexcept {
        return template_.Get();
    }

    // 전역 자리 수다.
    usize GlobalSlotCount() const noexcept {
        return globals_.Size();
    }

    // handle 자리의 값이다(SR1a는 GlobalInstanceData만 — 다른 종류·범위 밖·무효는 nullptr).
    void* GetMutable(StateTreeDataHandle handle) noexcept;

    // handle 자리 값의 형식이다(없으면 빈 TypeId).
    TypeId TypeOf(StateTreeDataHandle handle) const noexcept;

private:
    const StateTreeInstanceValue* Slot(StateTreeDataHandle handle) const noexcept;

    Allocator& allocator_;
    SharedPtr<const StateTreeTemplate> template_;
    Array<StateTreeInstanceValue> globals_;
};

} // namespace rocks
