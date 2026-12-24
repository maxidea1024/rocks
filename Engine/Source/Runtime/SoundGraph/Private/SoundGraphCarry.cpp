#include <SoundGraph/SoundGraphCarry.h>

#include <Platform/Memory.h>

// 재생 중 교체의 노드 상태 잇기다(Docs/Design/AudioSystem 3.60b절).
namespace rocks::soundgraph {

namespace {

// address가 items 안의 원소인가.
template <class T>
bool IsElementOf(Span<const T> items, const T* address) noexcept {
    const auto first = reinterpret_cast<uptr>(items.Data());
    const auto at = reinterpret_cast<uptr>(address);
    return at >= first && at < first + items.Size() * sizeof(T);
}

// 프로그램이 쥔 글(글 테이블이나 clip의 cue 이름)인가.
bool OwnsString(const SoundGraphProgram& program, const SoundGraphString* text) noexcept {
    if (IsElementOf(program.Strings(), text)) {
        return true;
    }

    for (const SoundGraphClip& clip : program.Clips()) {
        if (clip.info && IsElementOf(Span<const SoundGraphString>(clip.info->labels.Data(),
                                                                  clip.info->labels.Size()),
                                     text)) {
            return true;
        }
    }

    return false;
}

bool OwnsPcm(const SoundGraphProgram& program, const SoundPcm* pcm) noexcept {
    for (const SoundGraphClip& clip : program.Clips()) {
        if (clip.pcm.Get() == pcm) {
            return true;
        }
    }

    return false;
}

bool OwnsClipInfo(const SoundGraphProgram& program, const SoundGraphClipInfo* info) noexcept {
    for (const SoundGraphClip& clip : program.Clips()) {
        if (clip.info.Get() == info) {
            return true;
        }
    }

    return false;
}

bool OwnsBank(const SoundGeneratorWaveTableBanks* banks,
              const SoundGraphWaveTableBank* bank) noexcept {
    for (uint32 slot = 0; banks != nullptr && slot < banks->count; ++slot) {
        if (banks->banks[slot].Get() == bank) {
            return true;
        }
    }

    return false;
}

// matches가 참인 첫 소유자를 쥔다.
template <class Matches>
void HoldFirst(Span<SoundGraphPreviousOwner*> owners, const Matches& matches) noexcept {
    for (SoundGraphPreviousOwner* owner : owners) {
        if (matches(*owner)) {
            owner->held = true;
            return;
        }
    }
}

} // namespace

void SoundNodeCarry::CopyState() const noexcept {
    if (stateBytes != 0) {
        platform::MemoryCopy(to, from, stateBytes);
    }
}

void SoundNodeCarry::CopyShared() const noexcept {
    if (toShared != nullptr && fromShared != nullptr && toShared != fromShared) {
        platform::MemoryCopy(toShared, fromShared, sharedBytes);
    }
}

void SoundNodeCarry::HoldString(const SoundGraphString* text) const noexcept {
    if (text == nullptr || (program != nullptr && OwnsString(*program, text))) {
        return;
    }

    HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
        return OwnsString(*owner.program, text);
    });
}

void SoundNodeCarry::HoldClip(const SoundGraphClip* clip) const noexcept {
    if (clip != nullptr) {
        HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
            return IsElementOf(owner.program->Clips(), clip);
        });
    }
}

void SoundNodeCarry::HoldPcm(const SoundPcm* pcm) const noexcept {
    if (pcm == nullptr || (program != nullptr && OwnsPcm(*program, pcm))) {
        return;
    }

    HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
        return OwnsPcm(*owner.program, pcm);
    });
}

void SoundNodeCarry::HoldClipInfo(const SoundGraphClipInfo* info) const noexcept {
    if (info == nullptr || (program != nullptr && OwnsClipInfo(*program, info))) {
        return;
    }

    HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
        return OwnsClipInfo(*owner.program, info);
    });
}

void SoundNodeCarry::HoldBank(const SoundGraphWaveTableBank* bank) const noexcept {
    if (bank == nullptr || OwnsBank(waveTableBanks, bank)) {
        return;
    }

    HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
        return OwnsBank(owner.waveTableBanks.Get(), bank);
    });
}

void SoundNodeCarry::HoldPatcher(const SoundGraphSignalPatcher* patcher) const noexcept {
    if (patcher != nullptr) {
        HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
            return owner.patcher.Get() == patcher;
        });
    }
}

void SoundNodeCarry::HoldStream(const SoundGraphClipStream* stream) const noexcept {
    if (stream != nullptr) {
        HoldFirst(owners, [&](const SoundGraphPreviousOwner& owner) noexcept {
            return owner.streamTable != nullptr && owner.streamTable->Contains(stream);
        });
    }
}

void SoundNodeCarry::HoldElements(SoundPinType type, const void* elements,
                                  uint32 count) const noexcept {
    switch (type) {
    case SoundPinType::String:
        for (uint32 index = 0; index < count; ++index) {
            HoldString(static_cast<const SoundGraphString* const*>(elements)[index]);
        }

        break;
    case SoundPinType::Clip:
        for (uint32 index = 0; index < count; ++index) {
            HoldClip(static_cast<const SoundGraphClip* const*>(elements)[index]);
        }

        break;
    case SoundPinType::WaveTableBank:
        for (uint32 index = 0; index < count; ++index) {
            HoldBank(static_cast<const SoundGraphWaveTableBank* const*>(elements)[index]);
        }

        break;
    default:
        break;
    }
}

void CopySoundNodeState(SoundNodeCarry& carry) noexcept {
    carry.CopyState();
}

} // namespace rocks::soundgraph
