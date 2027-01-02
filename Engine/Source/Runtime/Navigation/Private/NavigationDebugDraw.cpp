// World 내비게이션 시스템의 디버그 표시(Docs/Design/Navigation 9.5·9.6절).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDebugConfig.h"
#include "NavDebugDraw.h"
#include "NavCustomLinkTable.h"
#include "NavDebugElements.h"
#include "NavDebugInformation.h"
#include "NavDebugLabels.h"
#include "NavDynamicState.h"
#include "NavEditorState.h"
#include "NavLinkDefinitionDraw.h"
#include "NavigationLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>
#include <string.h>

namespace rocks {

namespace {

// agent의 다시 짓는 tile이다. 실행 중 갱신이 없거나 표시를 끄면 비어 있다.
navigation::NavRebuildingTiles RebuildingTilesOf(const navigation::NavDynamicState* state,
                                                 const navigation::NavDebugConfig& config,
                                                 usize agent) noexcept {
    navigation::NavRebuildingTiles tiles;
    if (state == nullptr || !config.rebuilding || agent >= state->pending.Size()) {
        return tiles;
    }

    const navigation::NavPendingTiles& pending = state->pending[agent];
    tiles.queued = &pending.queued;
    tiles.building = &pending.building;
    tiles.now = state->displayTime;
    if (tiles.now < pending.lastRebuiltUntil) {
        tiles.rebuiltUntil = &pending.rebuiltUntil;
    }

    return tiles;
}

} // namespace

void NavigationWorldSubsystem::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    if (world_ == nullptr) {
        return;
    }

    const navigation::NavDebugConfig config = navigation::ReadNavDebugConfig(*world_);
    // 쓰지 않는 동안 모은 형상을 쥐고 있지 않는다.
    if (dynamic_ && dynamic_->debugCollection.valid && !(config.enabled && config.geometry)) {
        dynamic_->debugCollection = navigation::NavDebugCollection();
    }

    if (!config.enabled) {
        return;
    }

    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (config.agent != navigation::NavDrawAllAgents &&
            static_cast<usize>(config.agent) != agent) {
            continue;
        }

        bool showsRebuilding = true;
#if ROCKS_WITH_EDITOR_DATA
        // 옆에 짓는 navmesh의 좌표다(15.5절). 보이는 navmesh에서는 다른 자리다.
        showsRebuilding = !editor_ || !editor_->agents[agent].atSide;
#endif
        const navigation::NavRebuildingTiles rebuilding =
            showsRebuilding ? RebuildingTilesOf(dynamic_.Get(), config, agent)
                            : navigation::NavRebuildingTiles();
        if (Result<void> drawn = navigation::DrawNavMesh(navMeshes_[agent], config.options,
                                                         rebuilding, view.location, out);
            !drawn) {
            ReportDebugFailure("navmesh", drawn.Error());
        }
    }

    if (config.options.links) {
        if (Result<void> drawn =
                navigation::DrawSelectedLinkDefinitions(*world_, areas_, agents_.View(), out);
            !drawn) {
            ReportDebugFailure("link definitions", drawn.Error());
        }
    }

    if (Result<void> drawn = DrawDebugInputs(config, view.location, out); !drawn) {
        ReportDebugFailure("build input", drawn.Error());
    }
}

Result<void> NavigationWorldSubsystem::DrawDebugInputs(const navigation::NavDebugConfig& config,
                                                       const Vec3d& viewer,
                                                       LineBatcher& out) noexcept {
    if (!dynamic_) {
        return Result<void>::Success();
    }

    navigation::NavDynamicState& state = *dynamic_;
    if (config.geometry) {
        const PhysicsSettings physics = WorldPhysicsSettings(*world_);
        navigation::NavDebugCollection& collection = state.debugCollection;
        const bool surfaces = BuildsFromSurfaces();
        // 모든 agent를 그릴 때는 agent 0의 바닥을 보인다.
        const usize agent =
            config.agent == navigation::NavDrawAllAgents ? 0 : static_cast<usize>(config.agent);
        if (surfaces && agent < navMeshes_.Size() &&
            (collection.surfaceAgent != agent ||
             collection.surfaceSerial != navMeshes_[agent].BuildSerial() ||
             collection.surfaceVersion != navMeshes_[agent].Version())) {
            collection.valid = false;
        }

        if (Result<bool> updated = navigation::UpdateDebugCollection(
                *world_, physics, areas_, state, config.options.fillDistance, viewer,
                collectWarnings_, state.debugCollection);
            !updated) {
            return Result<void>::Failure(updated.Error());
        } else if (updated.Value() && surfaces && agent < navMeshes_.Size()) {
            if (Result<void> added = AppendDebugSurfaces(agent, collection); !added) {
                collection = navigation::NavDebugCollection();
                return added;
            }
        }

        navigation::DrawDebugCollection(state.debugCollection, viewer, out);
    }

    if (!config.elements) {
        return Result<void>::Success();
    }

    return navigation::DrawNavElements(state.index, config.options, viewer, out);
}

void NavigationWorldSubsystem::DrawDebugText(const DebugDrawView& view,
                                             DebugTextBatch& out) noexcept {
    if (world_ == nullptr) {
        return;
    }

    const navigation::NavDebugConfig config = navigation::ReadNavDebugConfig(*world_);
    if (!config.enabled) {
        return;
    }

    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (config.agent != navigation::NavDrawAllAgents &&
            static_cast<usize>(config.agent) != agent) {
            continue;
        }

        if (config.information) {
            navigation::AddNavMeshInformation(navMeshes_[agent], InformationOf(agent, config), out);
        }

        // 글자를 다 넣지 못한 것은 DebugTextSubsystem이 알린다. 여기서는 꺼내기 실패만 본다.
        if (Result<void> added =
                navigation::AddNavMeshLabels(navMeshes_[agent], config.labels, config.options,
                                             world_->Objects().Names(), view.location, out);
            !added) {
            ReportDebugFailure("labels", added.Error());
        }
    }
}

navigation::NavDebugInformation
NavigationWorldSubsystem::InformationOf(usize agent,
                                        const navigation::NavDebugConfig& config) const noexcept {
    navigation::NavDebugInformation information;
    information.agent = agent;
    information.generation = runtimeGeneration_;
    // 경계가 바뀌면 마지막 바뀜에서 잠시 기다렸다가 전체를 다시 짓는다.
    information.needsRebuild =
        fullRebuildRequested_ || (dynamic_ && dynamic_->boundsRebuildScheduled);
    information.activeTilesOnly = activeTiles_;
    information.smartLinks = customLinks_ ? customLinks_->entries.Size() : 0;
    information.buildTimes = config.options.buildTimes || config.labels.buildTimes;
    if (dynamic_) {
        information.invokers = dynamic_->invokerSamples.Size();
        if (agent < dynamic_->pending.Size()) {
            const navigation::NavPendingTiles& pending = dynamic_->pending[agent];
            information.activeTiles = pending.active.Count();
            information.runningTiles = pending.building.Count();
            information.waitingTiles = pending.queued.Count();
        }
    }

    return information;
}

void NavigationWorldSubsystem::ReportDebugFailure(const char* part, ErrorCode error) noexcept {
    if (debugDrawFailureLogged_) {
        return;
    }

    debugDrawFailureLogged_ = true;
    Log::Warning(navigation::LogNavigation,
                 "Navigation debug drawing is incomplete ({Part}: {Error}; reported once per "
                 "world)",
                 StringView(part, strlen(part)), ErrorCodeName(error));
}

void NavigationWorldSubsystem::NoteRebuiltTiles(
    [[maybe_unused]] usize agent, [[maybe_unused]] Span<const NavTileData> tiles) noexcept {
#if ROCKS_DEBUG_DRAWING
    if (!dynamic_ || tiles.IsEmpty()) {
        return;
    }

    navigation::NavPendingTiles& pending = dynamic_->pending[agent];
    const double now = dynamic_->displayTime;
    if (now >= pending.lastRebuiltUntil) {
        pending.rebuiltUntil.Clear();
    }

    const navigation::NavDebugConfig config = navigation::ReadNavDebugConfig(*world_);
    if (!config.enabled || !config.rebuilding || config.rebuiltSeconds == 0.0) {
        return;
    }

    const double until = now + config.rebuiltSeconds;
    pending.lastRebuiltUntil = math::Max(pending.lastRebuiltUntil, until);
    for (const NavTileData& tile : tiles) {
        // 적지 못한 tile은 붉게 보이지 않을 뿐이다. navmesh는 이미 바뀌었다.
        (void)pending.rebuiltUntil.InsertOrAssign(navigation::TileKeyOf(tile.Coord()), until);
    }
#endif
}

} // namespace rocks
