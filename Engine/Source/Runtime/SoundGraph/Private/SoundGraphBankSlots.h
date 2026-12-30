#pragma once

#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphTypes.h>

// 프로그램 WaveTable·WaveTableBankArray 값 도우미다(Docs/Design/AudioSystem 3.57.47절 f10d1).
// 프로그램은 bank를 모르므로 bank 배열 원소마다 bank 칸 번호(int64 — NoSoundClip은 bank 없음)를
// 담는다. 인스턴스가 생성 때 자기 bank 표로 주소 배열 사본을 만든다(빌더·형식·인스턴스만 쓴다).
namespace rocks::soundgraph {

// bank 배열 원소(bank 주소)는 저장소 한 칸(u64)이다 — 칸 번호도 같은 자리에 담는다.
static_assert(sizeof(const SoundGraphWaveTableBank*) == sizeof(uint64),
              "bank array elements must fill one storage word");

// array가 유한한 표본만 담은 Float 배열인가(WaveTable 표는 늘 유한하다 — f10a 불변).
inline bool IsFiniteFloatArray(const SoundGraphArray& array) noexcept {
    if (array.type != SoundPinType::FloatArray) {
        return false;
    }

    const auto* samples = reinterpret_cast<const float*>(array.storage.Data());
    for (uint32 index = 0; index < array.count; ++index) {
        if (!platform::PlatformMath::IsFinite(samples[index])) {
            return false;
        }
    }

    return true;
}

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
