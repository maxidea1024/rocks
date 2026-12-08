#include <SoundGraph/SoundGraphBeatClocks.h>

#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 장치 시계 표다(Docs/Design/AudioSystem 3.57.44절 f7e). seqlock: 쓰는 쪽은 판을 홀수로 올리고
// (release fence) 내용 word를 쓴 뒤 짝수로 올린다(release). 읽는 쪽은 판(acquire) → 내용(relaxed)
// → acquire fence → 판 재확인이고, 홀수·불일치면 버린다(대기하지 않는다 — 믹서 seqlock과 같다).
namespace rocks::soundgraph {

namespace {

constexpr uint32 BeatClockWritingBit = 1;
constexpr uint32 BeatClockVersionStep = 2;

} // namespace

void SoundGraphBeatClocks::Store(Cell& cell, const uint64* words) noexcept {
    const uint32 version = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&cell.version);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&cell.version,
                                                          version + BeatClockWritingBit);
    platform::AtomicThreadFence<platform::MemoryOrder::Release>();
    for (usize word = 0; word < StateWords; ++word) {
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&cell.words[word], words[word]);
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&cell.version,
                                                          version + BeatClockVersionStep);
}

void SoundGraphBeatClocks::Publish(uint32 slot, uint32 scene, uint32 sceneEpoch, StringView name,
                                   const SoundGraphBeatClockState& state) noexcept {
    if (slot >= SoundGraphBeatClockSlots || name.ByteCount() > SoundGraphBeatClockNameBytes) {
        return;
    }

    Cell& cell = cells_[slot];
    cell.live = true;
    cell.generation = state.generation;
    cell.scene = scene;
    cell.sceneEpoch = sceneEpoch;
    cell.nameBytes = static_cast<uint32>(name.ByteCount());
    platform::MemoryCopy(cell.name, name.Data(), cell.nameBytes);

    uint64 words[StateWords] = {};
    platform::MemoryCopy(words, &state, sizeof(state));
    // 쓰는 쪽만 word를 고치므로 제어 쪽은 relaxed 없이 비교해도 된다(같으면 판을 두어 노드가 다시
    // 복사하지 않게 한다).
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&cell.version) != 0 &&
        platform::MemoryCompare(words, cell.words, sizeof(words)) == 0) {
        return;
    }

    Store(cell, words);
}

void SoundGraphBeatClocks::Clear(uint32 slot) noexcept {
    if (slot >= SoundGraphBeatClockSlots || !cells_[slot].live) {
        return;
    }

    Cell& cell = cells_[slot];
    cell.live = false;
    cell.generation = 0;
    cell.nameBytes = 0;
    const uint64 words[StateWords] = {};
    Store(cell, words);
}

SoundGraphBeatClockRef SoundGraphBeatClocks::Find(uint32 scene, uint32 sceneEpoch,
                                                  StringView name) const noexcept {
    if (name.IsEmpty()) {
        return SoundGraphBeatClockRef{};
    }

    for (uint32 slot = 0; slot < SoundGraphBeatClockSlots; ++slot) {
        const Cell& cell = cells_[slot];
        if (cell.live && cell.scene == scene && cell.sceneEpoch == sceneEpoch &&
            StringView(cell.name, cell.nameBytes) == name) {
            return SoundGraphBeatClockRef{slot, cell.generation};
        }
    }

    return SoundGraphBeatClockRef{};
}

uint32 SoundGraphBeatClocks::Version(uint32 slot) const noexcept {
    return slot < SoundGraphBeatClockSlots
               ? platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cells_[slot].version)
               : 0u;
}

bool SoundGraphBeatClocks::Read(uint32 slot, SoundGraphBeatClockState& out,
                                uint32& version) const noexcept {
    if (slot >= SoundGraphBeatClockSlots) {
        return false;
    }

    const Cell& cell = cells_[slot];
    const uint32 before = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.version);
    if (before == 0 || (before & BeatClockWritingBit) != 0) {
        return false;
    }

    uint64 words[StateWords];
    for (usize word = 0; word < StateWords; ++word) {
        words[word] = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&cell.words[word]);
    }

    platform::AtomicThreadFence<platform::MemoryOrder::Acquire>();
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&cell.version) != before) {
        return false;
    }

    platform::MemoryCopy(&out, words, sizeof(out));
    version = before;
    return true;
}

} // namespace rocks::soundgraph
