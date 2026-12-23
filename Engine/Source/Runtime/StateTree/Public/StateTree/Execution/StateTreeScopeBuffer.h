#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 평가하는 동안만 사는 노드 instance들의 버퍼다(Docs/Design/StateTree 4.3절 SRD27·10.7절).
// StateTreeInstanceData가 가지고, 도는 template들의 최대 요구만큼 커진다. 안의 값은 쓰는 쪽이
// 만들고 없앤다.
class ROCKS_STATETREE_API StateTreeScopeBuffer {
public:
    explicit StateTreeScopeBuffer(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~StateTreeScopeBuffer() noexcept;
    StateTreeScopeBuffer(const StateTreeScopeBuffer&) = delete;
    StateTreeScopeBuffer& operator=(const StateTreeScopeBuffer&) = delete;

    // 잡은 적이 없으면 nullptr이다.
    void* Data() const noexcept {
        return memory_;
    }

    // size와 alignment를 채우게 한다(0이면 아무 일도 없다). 주소가 바뀔 수 있으므로 안에 값이 없을
    // 때만 부른다. 할당 실패면 앞의 버퍼가 그대로다.
    Result<void> TryReserve(usize size, usize alignment) noexcept;

    void Free() noexcept;

private:
    Allocator& allocator_;
    void* memory_ = nullptr;
    usize size_ = 0;
    usize alignment_ = 0;
};

} // namespace rocks
