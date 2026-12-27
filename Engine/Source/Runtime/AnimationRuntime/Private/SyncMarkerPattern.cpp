#include <AnimationRuntime/SyncMarkerPattern.h>
#include <Core/Assert.h>

namespace rocks {

namespace sync_marker_pattern {

// 같은 순간으로 보는 두 마커의 시간 차이(초)다.
constexpr double SameMarkerSeconds = 1.0e-4;

bool IsCommon(Span<const Name> common, Name name) noexcept {
    for (const Name& other : common) {
        if (other == name) {
            return true;
        }
    }

    return false;
}

} // namespace sync_marker_pattern

Result<void> AppendSyncMarkers(Span<const ClipSyncMarker> markers, double playLength,
                               Span<const Name> common, Array<Name>& names,
                               Array<double>& seconds) noexcept {
    using namespace sync_marker_pattern;
    const usize first = names.Size();
    for (const ClipSyncMarker& marker : markers) {
        if (!common.IsEmpty() && !IsCommon(common, marker.name)) {
            continue;
        }

        const double time = static_cast<double>(marker.time);
        if (names.Size() > first && names.Last() == marker.name &&
            time - seconds.Last() <= SameMarkerSeconds) {
            continue;
        }

        if (auto pushed = names.TryPushBack(marker.name); !pushed) {
            return pushed;
        }

        if (auto pushed = seconds.TryPushBack(time); !pushed) {
            return pushed;
        }
    }

    // 반복하면 클립의 끝과 처음은 같은 순간이다.
    const usize added = names.Size() - first;
    if (added > 1 && names.Last() == names[first] &&
        playLength + seconds[seconds.Size() - added] - seconds.Last() <= SameMarkerSeconds) {
        (void)names.TryPopBack();
        (void)seconds.TryPopBack();
    }

    return Result<void>::Success();
}

uint32 FindSyncMarkerPeriod(Span<const Name> names) noexcept {
    const usize count = names.Size();
    for (usize period = 1; period < count; ++period) {
        if (count % period != 0) {
            continue;
        }

        usize at = period;
        while (at < count && names[at] == names[at - period]) {
            ++at;
        }

        if (at == count) {
            return static_cast<uint32>(period);
        }
    }

    return static_cast<uint32>(count);
}

SyncMarkerRun FindSyncMarkerRun(Span<const Name> common, Span<const Name> names,
                                uint32 edge) noexcept {
    ROCKS_ASSERT(!common.IsEmpty() && static_cast<usize>(edge) + 1 < names.Size());
    const uint32 period = static_cast<uint32>(common.Size());
    const uint32 total = static_cast<uint32>(names.Size());
    SyncMarkerRun best;
    for (uint32 at = 0; at < period; ++at) {
        // names[edge]가 common[at]일 때다. 거기서 앞뒤로 넓힌다.
        if (names[edge] != common[at] || names[edge + 1] != common[(at + 1) % period]) {
            continue;
        }

        SyncMarkerRun run;
        run.first = edge;
        run.phase = at;
        while (run.first > 0 && names[run.first - 1] == common[(run.phase + period - 1) % period]) {
            --run.first;
            run.phase = (run.phase + period - 1) % period;
        }

        uint32 end = edge + 2;
        uint32 next = (at + 2) % period;
        while (end < total && names[end] == common[next]) {
            ++end;
            next = (next + 1) % period;
        }

        run.count = end - run.first;
        if (run.count > best.count || (run.count == best.count && run.phase < best.phase)) {
            best = run;
        }
    }

    return best;
}

Optional<uint32> FindSyncMarkerPhase(Span<const Name> common, Span<const Name> names) noexcept {
    ROCKS_ASSERT(!common.IsEmpty());
    if (names.IsEmpty() || names.Size() % common.Size() != 0) {
        return Optional<uint32>();
    }

    for (usize phase = 0; phase < common.Size(); ++phase) {
        usize at = 0;
        while (at < names.Size() && names[at] == common[(at + phase) % common.Size()]) {
            ++at;
        }

        if (at == names.Size()) {
            return Optional<uint32>(static_cast<uint32>(phase));
        }
    }

    return Optional<uint32>();
}

} // namespace rocks
