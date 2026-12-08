#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SoundGraph/SoundGraphProgram.h>

// 같은 프로그램 인스턴스들이 나누는 노드 상태 표다(Docs/Design/AudioSystem 3.57.32절 — Random
// Get·Shuffle 공유 상태). 공유 묶음(노드 sharedGroup — 3.57.46절 f9b1)마다 그 종류의 sharedBytes
// 칸이 하나 있고 같은 묶음 노드는 그 칸을 나눈다(공유 칸 없는 노드는 null).
// 표는 한 장치의 인스턴스만 쓴다 — 그 장치의 AudioRT 하나에서 돌아 잠금이 없다. 만들기·놓기는
// 제어 쪽이다(인스턴스가 SharedPtr로 쥔다).
//
// 사용 예(팩토리 — scope마다 하나):
//   auto states = SoundGraphSharedStates::TryCreate(*program, allocator);
//   auto instance = SoundGraphInstance::TryCreate(program, environment, allocator, states.Value());
namespace rocks::soundgraph {

class ROCKS_SOUNDGRAPH_API SoundGraphSharedStates {
public:
    explicit SoundGraphSharedStates(Allocator& allocator) noexcept;
    ~SoundGraphSharedStates() noexcept;

    SoundGraphSharedStates(const SoundGraphSharedStates&) = delete;
    SoundGraphSharedStates& operator=(const SoundGraphSharedStates&) = delete;

    // program의 공유 칸을 만들고 각 노드 종류의 sharedInit으로 초기화한다. 공유 칸이 있는 노드가
    // 없으면 빈 표다. 오류: 할당 실패.
    static Result<SharedPtr<SoundGraphSharedStates>> TryCreate(const SoundGraphProgram& program,
                                                               Allocator& allocator) noexcept;

    // 노드(프로그램 실행 순 번호)의 공유 칸이다(없으면 null).
    void* Block(uint32 node) const noexcept;

    bool IsEmpty() const noexcept {
        return bytes_ == 0;
    }

private:
    Allocator& allocator_;
    uint8* storage_ = nullptr;
    usize bytes_ = 0;
    // 노드마다 칸 offset이다(같은 묶음은 같은 값, 없으면 NoSoundSlot).
    Array<uint32> offsets_;
};

} // namespace rocks::soundgraph
