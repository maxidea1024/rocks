#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundPreviewPinWatch.h"

#include <Core/Move.h>
#include <SoundGraphTools/SoundGraphProbeTable.h>

// 미리듣기가 보는 출력 핀이다(Docs/Design/AudioSystem 3.60b.4절).
namespace rocks::editor {

SoundPreviewPinWatch::SoundPreviewPinWatch(Allocator& allocator) noexcept
    : allocator_(allocator), pins_(allocator), places_(allocator) {
}

Result<void> SoundPreviewPinWatch::SetPins(Span<const SoundPreviewPin> pins) noexcept {
    bool same = pins.Size() == pins_.Size();
    for (usize index = 0; same && index < pins.Size(); ++index) {
        same = pins[index] == pins_[index];
    }

    if (same) {
        return Result<void>::Success();
    }

    Array<SoundPreviewPin> next(allocator_);
    if (auto copied = next.TryAppend(pins); !copied) {
        return copied;
    }

    pins_ = Move(next);
    places_.Clear();
    stale_ = true;
    return Result<void>::Success();
}

void SoundPreviewPinWatch::Reset() noexcept {
    places_.Clear();
    set_.Reset();
    stale_ = true;
}

Result<SharedPtr<soundgraph::SoundGraphProbeSet>>
SoundPreviewPinWatch::Rebuild(SharedPtr<const soundgraph::SoundGraphProgram> program,
                              const soundgraph::SoundGraphProbeTable& table) noexcept {
    using Output = Result<SharedPtr<soundgraph::SoundGraphProbeSet>>;
    Reset();
    // 실패해도 핀이나 프로그램이 바뀔 때까지 다시 하지 않는다.
    stale_ = false;
    if (!program) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    Array<Place> places(allocator_);
    Array<soundgraph::SoundGraphProbe> probes(allocator_);
    if (auto sized = places.TryResize(pins_.Size()); !sized) {
        return Output::Failure(sized.Error());
    }

    for (usize index = 0; index < pins_.Size(); ++index) {
        const soundgraph::SoundGraphPinOrigin* origin =
            table.Find(pins_[index].node, pins_[index].pin);
        Place& place = places[index];
        place.first = index;
        if (origin == nullptr) {
            place.missing = true;
            continue;
        }

        if (origin->fixed) {
            place.reading = soundgraph::ReadFixedSoundValue(*program, origin->value);
            continue;
        }

        for (uint32 known = 0; known < probes.Size(); ++known) {
            place.probe = probes[known] == origin->probe ? known : place.probe;
        }

        if (place.probe != soundgraph::NoSoundSlot) {
            place.first = 0;
            while (places[place.first].probe != place.probe) {
                ++place.first;
            }

            continue;
        }

        if (probes.Size() == soundgraph::MaxSoundGraphProbes) {
            continue;
        }

        place.probe = static_cast<uint32>(probes.Size());
        if (auto pushed = probes.TryPushBack(origin->probe); !pushed) {
            return Output::Failure(pushed.Error());
        }
    }

    if (!probes.IsEmpty()) {
        auto made =
            soundgraph::SoundGraphProbeSet::TryCreate(allocator_, Move(program), probes.View());
        if (!made) {
            return made;
        }

        set_ = Move(made.Value());
    }

    places_ = Move(places);
    return Output::Success(set_);
}

soundgraph::SoundGraphProbeReading SoundPreviewPinWatch::Read(usize index) noexcept {
    if (index >= places_.Size()) {
        return soundgraph::SoundGraphProbeReading{};
    }

    Place& place = places_[index];
    if (place.probe != soundgraph::NoSoundSlot && set_) {
        place.reading =
            place.first == index ? set_->Read(place.probe) : places_[place.first].reading;
    }

    return place.reading;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
