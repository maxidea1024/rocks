#pragma once

#include <AnimationGraph/AnimationNodeMemoryLayout.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 노드의 자료를 담는 메모리 한 덩어리다. 안의 객체를 만들고 지우는 일은 쓰는 쪽이 한다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다.
class ROCKS_ANIMATIONGRAPH_API AnimationNodeMemory {
public:
    explicit AnimationNodeMemory(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    AnimationNodeMemory(const AnimationNodeMemory&) = delete;
    AnimationNodeMemory& operator=(const AnimationNodeMemory&) = delete;
    ~AnimationNodeMemory() noexcept;

    // layout만큼 잡고 0으로 채운다. 앞에 잡은 것은 새것을 잡은 뒤에 돌려준다. 오류: 할당 실패. 그때
    // 앞의 것이 그대로다.
    Result<void> Allocate(const AnimationNodeMemoryLayout& layout) noexcept;

    // 다시 0으로 채운다.
    void Clear() noexcept;

    // offset은 layout이 준 자리다. 잡은 것이 없으면 nullptr이다.
    void* At(usize offset) const noexcept {
        return data_ == nullptr ? nullptr : data_ + offset;
    }

private:
    Allocator& allocator_;
    uint8* data_ = nullptr;
    usize bytes_ = 0;
};

} // namespace rocks
