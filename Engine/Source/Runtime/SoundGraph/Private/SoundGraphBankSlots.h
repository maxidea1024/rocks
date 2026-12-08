#pragma once

#include <SoundGraph/SoundGraphTypes.h>

// 프로그램 WaveTableBankArray 상수의 원소 표현이다(Docs/Design/AudioSystem 3.57.47절 f10d1).
// 프로그램은 bank를 모르므로 원소마다 bank 칸 번호(int64 — NoSoundClip은 bank 없음)를 담는다.
// 인스턴스가 생성 때 자기 bank 표로 주소 배열 사본을 만든다(빌더·형식·인스턴스만 쓴다).
namespace rocks::soundgraph {

// elements(WaveTableBank 값 — intValue가 칸 번호)를 array 저장소에 칸 번호로 쓴다. array는 같은
// 원소 수로 FillSoundGraphArray를 거친 WaveTableBankArray여야 한다.
inline void StoreProgramBankSlots(SoundGraphArray& array,
                                  Span<const SoundValue> elements) noexcept {
    for (usize index = 0; index < elements.Size() && index < array.storage.Size(); ++index) {
        array.storage[index] = static_cast<uint64>(static_cast<int64>(elements[index].intValue));
    }
}

// 프로그램 bank 배열 원소 index의 칸 번호다(NoSoundClip은 bank 없음).
inline int32 ProgramBankSlot(const SoundGraphArray& array, uint32 index) noexcept {
    return static_cast<int32>(static_cast<int64>(array.storage[index]));
}

} // namespace rocks::soundgraph
