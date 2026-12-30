#include "MaterialSceneRadiaWorldProbes.h"

#include <Core/Math/MathUtility.h>
#include <Shared/RadiaWorldProbeLayout.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using render::RadiaWorldProbeLayout;

uint32 WordOf(const Array<uint8>& bytes, usize index) noexcept {
    return reinterpret_cast<const uint32*>(bytes.Data())[index];
}

bool IsPlaced(uint32 entry) noexcept {
    return entry < render::RadiaWorldProbeMarked;
}

uint32 NumberOf(uint32 entry) noexcept {
    return entry & ~render::RadiaWorldProbeUnreadable;
}

bool HasSizes(const RadiaWorldProbeState& state) noexcept {
    const usize cells = RadiaWorldProbeCellBytes(state.layout);
    return cells != 0 && state.cells.Size() == cells && state.previousCells.Size() == cells &&
           state.state.Size() == RadiaWorldProbeStateBytes(state.layout);
}

} // namespace

usize RadiaWorldProbeCellBytes(const RadiaWorldProbeLayout& layout) noexcept {
    return usize{layout.CellCount()} * sizeof(uint32);
}

usize RadiaWorldProbeStateBytes(const RadiaWorldProbeLayout& layout) noexcept {
    return (render::RadiaWorldProbeStateHeadUints +
            usize{render::RadiaWorldProbeStateArrays} * layout.MaxProbes()) *
           sizeof(uint32);
}

void CheckRadiaWorldProbeState(const RadiaWorldProbeState& state, uint32 keepFrames, bool settled,
                               RadiaWorldProbeCheckFn check) noexcept {
    const bool sized = HasSizes(state);
    check(sized, "the world probe buffers have their sizes");
    if (!sized) {
        return;
    }

    const uint32 capacity = state.layout.MaxProbes();
    const uint32 taken = WordOf(state.state, render::RadiaWorldProbeStateTaken);
    const uint32 unused = WordOf(state.state, render::RadiaWorldProbeStateFree);
    const usize freeRow = render::RadiaWorldProbeStateHeadUints;
    const usize usedRow = freeRow + capacity;
    const usize tracedRow = usedRow + capacity;
    check(taken <= capacity && unused <= taken, "the world probe counts are in range");
    if (taken > capacity || unused > taken) {
        return;
    }

    // 번호마다 칸 표와 빈 자리 목록에 나온 횟수다.
    Array<uint8> seen(state.cells.GetAllocator());
    const bool counted = seen.TryResize(capacity).IsOk();
    check(counted, "the world probe check has its memory");
    if (!counted) {
        return;
    }

    for (uint8& count : seen) {
        count = 0;
    }

    uint32 placed = 0;
    uint32 wanted = 0;
    uint32 waiting = 0;
    uint32 wrong = 0;
    uint32 stale = 0;
    uint32 untracedReadable = 0;
    for (usize cell = 0; cell < state.layout.CellCount(); ++cell) {
        const uint32 entry = WordOf(state.cells, cell);
        if (!IsPlaced(entry)) {
            // 표시만 남은 칸은 없다.
            wrong += entry == render::RadiaWorldProbeMarked ? 1u : 0u;
            continue;
        }

        const uint32 probe = NumberOf(entry);
        if (probe >= taken || seen[probe] != 0) {
            ++wrong;
            continue;
        }

        seen[probe] = 1;
        ++placed;
        const uint32 used = WordOf(state.state, usedRow + probe);
        const uint32 traced = WordOf(state.state, tracedRow + probe);
        const bool readable = entry == probe;
        wanted += used == state.number ? 1u : 0u;
        waiting += used == state.number && !readable ? 1u : 0u;
        stale += state.number - used >= math::Max(keepFrames, 1u) ? 1u : 0u;
        untracedReadable += readable == (traced == 0) ? 1u : 0u;
    }

    for (usize index = 0; index < unused; ++index) {
        const uint32 probe = WordOf(state.state, freeRow + index);
        if (probe >= taken || seen[probe] != 0) {
            ++wrong;
            continue;
        }

        seen[probe] = 1;
    }

    printf("        world probes: update %u, %u of %u taken, %u placed, %u free, %u in use, %u "
           "waiting\n",
           state.number, taken, capacity, placed, unused, wanted, waiting);
    check(wanted > 0, "the screen uses world probes");
    check(wrong == 0, "every world probe is at one place");
    check(placed + unused == taken, "the taken world probes are in use or free");
    check(stale == 0, "unused world probes are freed");
    check(untracedReadable == 0, "only traced world probes are readable");
    if (settled) {
        check(waiting == 0, "the budget traces every world probe in time");
    }
}

void CheckRadiaWorldProbeMove(const RadiaWorldProbeState& state, const Vec3d& previousCamera,
                              const Vec3d& camera, RadiaWorldProbeCheckFn check) noexcept {
    if (!HasSizes(state)) {
        check(false, "the moved world probe buffers have their sizes");
        return;
    }

    const RadiaWorldProbeLayout& layout = state.layout;
    const int32 grid = static_cast<int32>(layout.grid);
    const usize clipmapCells = usize{layout.CellCount()} / layout.clipmaps;
    uint32 kept = 0;
    uint32 dropped = 0;
    uint32 moves = 0;
    for (uint32 clipmap = 0; clipmap < layout.clipmaps; ++clipmap) {
        const double size = layout.CellSize(clipmap);
        int32 moved[3];
        for (uint32 axis = 0; axis < 3; ++axis) {
            moved[axis] = static_cast<int32>(math::Floor(camera[axis] / size) -
                                             math::Floor(previousCamera[axis] / size));
            moves += moved[axis] != 0 ? 1u : 0u;
        }

        for (usize index = 0; index < clipmapCells; ++index) {
            const usize first = clipmap * clipmapCells;
            const uint32 before = WordOf(state.previousCells, first + index);
            if (!IsPlaced(before)) {
                continue;
            }

            const int32 number = static_cast<int32>(index);
            const int32 x = number % grid - moved[0];
            const int32 y = number / grid % grid - moved[1];
            const int32 z = number / (grid * grid) - moved[2];
            if (x < 0 || y < 0 || z < 0 || x >= grid || y >= grid || z >= grid) {
                continue;
            }

            const usize target = first + static_cast<usize>((z * grid + y) * grid + x);
            const uint32 after = WordOf(state.cells, target);
            const bool same = IsPlaced(after) && NumberOf(after) == NumberOf(before);
            kept += same ? 1u : 0u;
            dropped += same ? 0u : 1u;
        }
    }

    printf("        world probes after the move: %u kept, %u dropped\n", kept, dropped);
    check(moves > 0, "the camera crosses the cells of the world probes");
    // 놓은 것은 쓰지 않은 지 오래된 것뿐이다.
    check(kept > dropped * 3, "world probes stay at their places when the camera moves");
}

} // namespace sandbox
