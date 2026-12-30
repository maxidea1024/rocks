#pragma once

#include <AnimationGraph/AnimationGraphBinding.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

// 그래프 하나를 메시마다 연결한 것을 찾는 표다(Docs/Design/AnimationGraph 15.2절). 같은 그래프와
// 메시를 쓰는 컴포넌트가 연결 하나를 함께 쓴다. 연결을 약하게 쥐므로 마지막 컴포넌트가 놓으면
// 연결도 사라진다.
//
// 사용 예:
//   SharedPtr<const AnimationGraphBinding> binding = table.Find(mesh.generation);
//   if (!binding) { ... /* 만들고 */ (void)table.Add(mesh.generation, binding); }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 게임 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API AnimationGraphBindingTable {
public:
    explicit AnimationGraphBindingTable(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // meshGeneration은 메시 사본의 번호(SkinnedMeshShared::generation)다. 없으면 비어 있다.
    SharedPtr<const AnimationGraphBinding> Find(uint64 meshGeneration) const noexcept;

    // 새 연결을 넣고 사라진 연결의 항목을 치운다. 오류: 할당 실패. 그때 표는 그대로다.
    // 계약(ROCKS_ASSERT): 같은 번호의 살아 있는 연결이 없다.
    Result<void> Add(uint64 meshGeneration,
                     const SharedPtr<const AnimationGraphBinding>& binding) noexcept;

    // 치우지 않은 항목의 수다.
    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        uint64 meshGeneration = 0;
        WeakPtr<const AnimationGraphBinding> binding;
    };

    Array<Entry> entries_;
};

} // namespace rocks
