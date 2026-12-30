#include <WorldIntegration/Rendering/TerrainGrassMapQueue.h>

#include <Core/Move.h>
#include <RenderData/RenderTerrainGrassMap.h>

// Docs/Design/Renderer 55.7절 TNR10.
namespace rocks {

TerrainGrassMapQueue::TerrainGrassMapQueue(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> TerrainGrassMapQueue::Add(Entry&& entry) noexcept {
    return entries_.TryPushBack(Move(entry));
}

void TerrainGrassMapQueue::Cancel(uint32 request) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].result.request == request) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

void TerrainGrassMapQueue::Load(Entry& entry) noexcept {
    entry.state = State::Loaded;
}

void TerrainGrassMapQueue::Finish(Entry& entry, ErrorCode error) noexcept {
    entry.state = State::Finished;
    entry.result.error = error;
    entry.result.heights.Clear();
    entry.result.weights.Clear();
    entry.result.physicalMaterials.Clear();
}

void TerrainGrassMapQueue::Commit(bool accepted) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Loaded) {
            entry.state = accepted ? State::Sent : State::Waiting;
        }
    }
}

bool TerrainGrassMapQueue::Deliver(uint32 request, ErrorCode error,
                                   Span<const uint8> pixels) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != State::Sent || entry.result.request != request) {
            continue;
        }

        if (error == ErrorCode::None) {
            const render::TerrainGrassMapLayout layout{entry.verts, entry.wanted.weightCount,
                                                       entry.wanted.readsPhysicalMaterial};
            auto decoded =
                render::DecodeTerrainGrassMap(pixels, layout, entry.result.heights,
                                              entry.result.weights, entry.result.physicalMaterials);
            error = decoded ? ErrorCode::None : decoded.Error();
        }

        if (error != ErrorCode::None) {
            Finish(entry, error);
        } else {
            entry.state = State::Finished;
        }

        return true;
    }

    return false;
}

void TerrainGrassMapQueue::FinishSent(ErrorCode error) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Sent) {
            Finish(entry, error);
        }
    }
}

void TerrainGrassMapQueue::FinishAll(ErrorCode error) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != State::Finished) {
            Finish(entry, error);
        }
    }
}

bool TerrainGrassMapQueue::Take(SceneTerrainGrassMap& out) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].state == State::Finished) {
            out = Move(entries_[index].result);
            (void)entries_.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

uint32 TerrainGrassMapQueue::WaitingCount() const noexcept {
    uint32 count = 0;
    for (const Entry& entry : entries_) {
        count += entry.state == State::Waiting ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
