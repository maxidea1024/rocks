// 볼륨마다의 찾기를 기억하고 몫을 나누는 일(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureEditorAllocator.h"
#include "VolumePainterSearches.h"

#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace rocks::editor {

VolumePainterSearches::VolumePainterSearches() noexcept
    : entries_(VirtualTextureEditorAllocator()), actors_(VirtualTextureEditorAllocator()) {
}

void VolumePainterSearches::BeginRound(usize actorsPerRound) noexcept {
    actors_.Clear();
    areActorsListed_ = false;
    budget_ = actorsPerRound;
    fewestPasses_ = nextFewestPasses_;
    nextFewestPasses_ = NumericLimits<uint32>::Max();
}

Result<VolumePainterState> VolumePainterSearches::Step(World& world, ObjectHandle volume,
                                                       const VolumePainterQuery& query) noexcept {
    using StateResult = Result<VolumePainterState>;
    if (!areActorsListed_) {
        auto listed = Result<void>::Success();
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (listed) {
                listed = actors_.TryPushBack(actor);
            }
        });
        if (!listed) {
            actors_.Clear();
            return StateResult::Failure(listed.Error());
        }

        areActorsListed_ = true;
    }

    auto search = Find(volume);
    if (!search) {
        return StateResult::Failure(search.Error());
    }

    VolumePainterSearch& found = *search.Value();
    usize waiting = 0;
    usize& budget = found.Passes() <= fewestPasses_ ? budget_ : waiting;
    auto state = found.Step(world, query, actors_.View(), budget);
    if (state && state.Value() != VolumePainterState::Found) {
        nextFewestPasses_ = math::Min(nextFewestPasses_, found.Passes());
    }

    return state;
}

Result<VolumePainterSearch*> VolumePainterSearches::Find(ObjectHandle volume) noexcept {
    using SearchResult = Result<VolumePainterSearch*>;
    for (usize step = 0; step < entries_.Size(); ++step) {
        const usize index = (nextEntry_ + step) % entries_.Size();
        if (entries_[index].volume == volume) {
            nextEntry_ = index + 1;
            return SearchResult::Success(&entries_[index].search);
        }
    }

    if (entries_.Size() >= Capacity) {
        if (auto removed = entries_.TryRemoveAt(0, 1); !removed) {
            return SearchResult::Failure(removed.Error());
        }
    }

    Entry entry;
    entry.volume = volume;
    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return SearchResult::Failure(pushed.Error());
    }

    nextEntry_ = entries_.Size();
    return SearchResult::Success(&entries_.Last().search);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
