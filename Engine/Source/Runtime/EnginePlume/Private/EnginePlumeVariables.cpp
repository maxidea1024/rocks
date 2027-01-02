#include "EnginePlumeVariables.h"

#include <Config/ConfigContext.h>

// EnginePlume 모듈의 CVar다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.9절
// — CVar 이름은 snake_case).
namespace rocks::engine_plume_variables {

constinit CVar<int32> DebugDrawEnabledVar =
    cvar::Var("plume.debug_draw.enabled", 1)
        .Help("Enables the debug lines of Plume DebugDraw ports. 0 draws nothing.");

constinit CVar<int32> StaticMeshUseInlineLodsOnlyVar =
    cvar::Var("plume.static_mesh.use_inline_lods_only", 2)
        .Help("Restricts Plume StaticMesh ports to the LODs kept in memory. 0 allows any LOD, 1 "
              "always uses inline LODs, 2 uses inline LODs unless the port allows sampling from "
              "streaming LODs.");

constinit CVar<bool> StaticMeshFailPortVar =
    cvar::Var("plume.static_mesh.fail_data_interface", false)
        .Help("Makes every Plume StaticMesh port fail to initialize (for testing).");

constinit CVar<int32> CollisionCpuEnabledVar =
    cvar::Var("plume.collision.cpu_enabled", 1)
        .Help("Enables the CPU line traces of Plume CollisionQuery ports. 0 makes synchronous "
              "traces report no hit and asynchronous traces queue nothing.");

// 컬렉션 값 반영
// 시점이다(Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.7절 —
// UE fx.Niagara.WorldManager.TickParameterCollectionsOncePerFrame의 반대 뜻).
constinit CVar<bool> CollectionsPublishEveryPhaseVar =
    cvar::Var("plume.collections.publish_every_phase", false)
        .Help("Publishes Plume parameter collection values before every tick phase instead of "
              "once at the start of the frame.");

// 효과 채널 늦은 쓰기 Warning이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.6절 — UE fx.Niagara.DataChannels.WarnOnLateWrites, 기본
// !UE_BUILD_SHIPPING).
constinit CVar<bool> ChannelsWarnOnLateWritesVar =
    cvar::Var("plume.channels.warn_on_late_writes", ROCKS_BUILD_RELEASE == 0)
        .Help("Warns when a Plume channel that enforces its tick phase order is written after its "
              "final write phase.");

Result<void> Register(config::ConfigContext& context) noexcept {
    // 다른 Plume 모듈도 이 영역을 쓸 수 있다. 먼저 등록한 쪽의 것을 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("plume");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.Register(DebugDrawEnabledVar); !registered) {
        return registered;
    }

    if (auto registered = context.Register(StaticMeshUseInlineLodsOnlyVar); !registered) {
        return registered;
    }

    if (auto registered = context.Register(StaticMeshFailPortVar); !registered) {
        return registered;
    }

    if (auto registered = context.Register(CollisionCpuEnabledVar); !registered) {
        return registered;
    }

    if (auto registered = context.Register(CollectionsPublishEveryPhaseVar); !registered) {
        return registered;
    }

    return context.Register(ChannelsWarnOnLateWritesVar);
}

} // namespace rocks::engine_plume_variables
