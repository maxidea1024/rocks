// 렌더 장면으로 grass map 그리기(Docs/Design/Terrain 6.8.2절 "그리는 쪽").
#include "TerrainSceneGrassRenderer.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainGrassSceneDriver.h"

#include <Core/Containers/SlotArray.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/Terrain/SceneTerrainGrassMap.h>
#include <World/World.h>

namespace rocks {

TerrainSceneGrassRenderer::TerrainSceneGrassRenderer(TerrainGrassSceneDriver& driver) noexcept
    : driver_(driver) {
}

RenderTerrainScene* TerrainSceneGrassRenderer::SceneOf(const World& world,
                                                       uint64 connection) noexcept {
    RenderTerrainScene* scene = world.GetRenderTerrainScene();
    return scene != nullptr && scene->ConnectionSerial() == connection ? scene : nullptr;
}

bool TerrainSceneGrassRenderer::IsAvailable(const World& world) const noexcept {
    const RenderTerrainScene* scene = world.GetRenderTerrainScene();
    return scene != nullptr && scene->ConnectionSerial() != 0 && driver_.CanRender();
}

uint64 TerrainSceneGrassRenderer::LoadingCount(const World&) const noexcept {
    return driver_.LoadingCount();
}

bool TerrainSceneGrassRenderer::IsPostponed(const World&) const noexcept {
    return !driver_.IsContentCurrent() && driver_.LoadingCount() == 0;
}

Result<uint64> TerrainSceneGrassRenderer::Begin(World& world,
                                                const TerrainGrassMapRequest& request) noexcept {
    using Ticket = Result<uint64>;
    if (!IsAvailable(world)) {
        return Ticket::Failure(ErrorCode::NotFound);
    }

    SlotHandle component{};
    bool isPending = false;
    auto read = world.With<TerrainComponent>(
        request.component, [&](const TerrainComponent& value) noexcept {
            component = value.RenderSceneComponent();
            isPending = value.IsSystemStateDirty(SystemStateKind::Render);
        });
    if (!read) {
        return Ticket::Failure(read.Error());
    }

    // 숨겼거나 보낼 자료가 없다.
    if (component.IsNull() && !isPending) {
        return Ticket::Failure(ErrorCode::NotFound);
    }

    // 요청을 넣은 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = entries_.TryEnsureCapacity(entries_.Size() + 1); !reserved) {
        return Ticket::Failure(reserved.Error());
    }

    RenderTerrainScene& scene = *world.GetRenderTerrainScene();
    Entry entry;
    entry.world = &world;
    entry.connection = scene.ConnectionSerial();
    if (isPending || !driver_.IsContentCurrent()) {
        // 장면은 아직 옛 값이나 옛 머티리얼로 그린다.
        entry.isDone = true;
        entry.result.error = ErrorCode::NotReady;
    } else {
        auto asked =
            scene.RequestGrassMap(component, {request.weightCount, request.readsPhysicalMaterial});
        if (!asked) {
            // 방금 읽은 component를 장면이 모르는 것은 지형이 사라진 것과 다르다(StaleHandle을
            // 그대로 주면 만들 것이 없는 component로 본다).
            return Ticket::Failure(asked.Error() == ErrorCode::StaleHandle
                                       ? ErrorCode::DependencyFailed
                                       : asked.Error());
        }

        entry.request = asked.Value();
    }

    entry.result.ticket = nextTicket_++;
    const uint64 ticket = entry.result.ticket;
    (void)entries_.TryPushBack(Move(entry));
    return Ticket::Success(ticket);
}

void TerrainSceneGrassRenderer::Cancel(uint64 ticket) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.result.ticket != ticket) {
            continue;
        }

        if (!entry.isDone) {
            if (RenderTerrainScene* scene = SceneOf(*entry.world, entry.connection)) {
                scene->CancelGrassMap(entry.request);
            }
        }

        (void)entries_.TryRemoveAt(index);
        return;
    }
}

void TerrainSceneGrassRenderer::Collect(World& world) noexcept {
    for (Entry& entry : entries_) {
        if (entry.world == &world && !entry.isDone && SceneOf(world, entry.connection) == nullptr) {
            entry.isDone = true;
            entry.result.error = ErrorCode::NotReady;
        }
    }

    RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (scene == nullptr) {
        return;
    }

    SceneTerrainGrassMap map(TerrainAllocator());
    while (scene->TakeGrassMap(map)) {
        for (Entry& entry : entries_) {
            if (entry.world != &world || entry.isDone || entry.request != map.request) {
                continue;
            }

            entry.isDone = true;
            entry.result.error = map.error;
            entry.result.heights = Move(map.heights);
            entry.result.weights = Move(map.weights);
            entry.result.physicalMaterials = Move(map.physicalMaterials);
            break;
        }
    }
}

bool TerrainSceneGrassRenderer::Take(World& world, TerrainGrassMapResult& out) noexcept {
    Collect(world);
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (entry.world != &world || !entry.isDone) {
            continue;
        }

        out = Move(entry.result);
        (void)entries_.TryRemoveAt(index);
        return true;
    }

    return false;
}

void TerrainSceneGrassRenderer::Wait(World& world) noexcept {
    bool isAsked = false;
    for (const Entry& entry : entries_) {
        isAsked = isAsked || entry.world == &world;
    }

    if (!isAsked) {
        return;
    }

    // 다시 보낼 렌더 값과 미룬 변경이 장면에 들어가게 한다.
    const Result<void> updated = world.UpdateEditorFrame(0.0);
    if (!updated && updated.Error() != reportedUpdate_) {
        Log::Error(LogTerrainEditor,
                   "The level could not be updated while its grass maps were drawn: {Error}",
                   ErrorCodeName(updated.Error()));
    }

    reportedUpdate_ = updated ? ErrorCode::None : updated.Error();
    driver_.Advance();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
