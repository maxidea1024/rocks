#pragma once

#include <AnimationGraph/AnimationPoseBuffer.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

// 캐릭터 하나의 평가가 쓰는 버퍼다(Docs/Design/AnimationGraph 14.7절). 모자라면 늘고 줄지 않는다.
// 버퍼마다 앞으로 읽을 노드의 수를 세고, 0이 되면 다시 쓴다. 버퍼의 주소는 늘어도 바뀌지 않는다.
class ROCKS_ANIMATIONGRAPH_API AnimationPoseBufferPool {
public:
    explicit AnimationPoseBufferPool(Allocator& allocator) noexcept
        : buffers_(allocator), readers_(allocator), free_(allocator) {
    }

    // 읽는 노드가 하나인 버퍼를 꺼낸다. 커브는 비어 있고 자세의 내용은 정하지 않는다. 오류: 할당
    // 실패.
    Result<uint32> Acquire(uint32 boneCount) noexcept;

    AnimationPoseBuffer& Buffer(uint32 index) noexcept {
        return *buffers_[index];
    }

    uint32 Readers(uint32 index) const noexcept {
        return readers_[index];
    }

    // 읽을 노드가 count만큼 더 있다. 저장한 pose를 여럿이 읽을 때 쓴다.
    void AddReaders(uint32 index, uint32 count) noexcept;

    // 노드 하나가 다 읽었다.
    void Release(uint32 index) noexcept;

    // 모두 놓는다. 평가가 도중에 실패했을 때 부른다.
    void ReleaseAll() noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(buffers_.Size());
    }

    uint32 FreeCount() const noexcept {
        return static_cast<uint32>(free_.Size());
    }

private:
    Array<UniquePtr<AnimationPoseBuffer>> buffers_;
    // 버퍼마다 앞으로 읽을 노드의 수다. 쓰지 않는 버퍼는 0이다.
    Array<uint32> readers_;
    // 쓰지 않는 버퍼의 번호다. 버퍼의 수만큼 자리를 잡아 두므로 넣을 때 실패하지 않는다.
    Array<uint32> free_;
};

} // namespace rocks
