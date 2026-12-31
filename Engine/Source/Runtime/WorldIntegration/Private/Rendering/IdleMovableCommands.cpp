#include "IdleMovableCommands.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <RenderData/RenderIdleMovableReport.h>
#include <World/ObjectName.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks::detail {

namespace {

constexpr LogCategory LogIdleMovableCommands{"WorldIntegration.RenderScene"};

StringView MobilityText(ComponentMobility mobility) noexcept {
    switch (mobility) {
    case ComponentMobility::Static:
        return "Static";
    case ComponentMobility::Stationary:
        return "Stationary";
    case ComponentMobility::Movable:
        return "Movable";
    }

    return "unknown";
}

// "Lamp#12 StaticMeshComponent#13: 6 shadow views, attached to a Static component"를 붙인다.
// 부모가 Movable이면 Static으로 바꿀 수 없으므로 함께 적는다. 컴포넌트가 없어졌으면 거짓이다.
bool AppendIdleMovable(World& world, ObjectHandle component, uint32 views,
                       StringBuilderBase& out) noexcept {
    ObjectHandle owner;
    ObjectHandle parent;
    if (!world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            owner = value.GetOwner();
            parent = value.Parent();
        })) {
        return false;
    }

    AppendObjectName(world, owner, out);
    out.Append(" ");
    AppendObjectName(world, component, out);
    out.AppendFormat(": {} shadow views, ", views);
    const auto mobility = world.With<SceneComponent>(
        parent, [](SceneComponent& value) noexcept { return value.Mobility(); });
    if (mobility) {
        out.AppendFormat("attached to a {} component\n", MobilityText(mobility.Value()));
    } else {
        out.Append("not attached\n");
    }

    return true;
}

Result<void> RunListIdleMovables(cvar::CommandContext& context) noexcept {
    auto* const scene = context.Target<RenderSceneSubsystem>();
    World* const world = scene != nullptr ? scene->GetWorldOrNull() : nullptr;
    const RenderSceneConnection* const connection =
        scene != nullptr ? scene->Connection() : nullptr;
    if (world == nullptr || connection == nullptr) {
        return context.Write("no world is drawing a scene\n");
    }

    const render::RenderIdleMovableList list = connection->IdleMovablesOf(*scene);
    if (!list.isCounted) {
        return context.Write("idle Movable meshes have not been counted yet; the first count comes "
                             "render.shadow.idle_movable_seconds after the scene starts, and 0 "
                             "turns it off\n");
    }

    StringBuilder<> text(context.GetAllocator());
    uint32 gone = 0;
    for (const render::RenderIdleMovable& idle : list.Listed()) {
        const Optional<ObjectHandle> component = scene->FindComponent(idle.instance);
        if (!component.HasValue() ||
            !AppendIdleMovable(*world, component.Value(), idle.views, text)) {
            ++gone;
        }
    }

    if (list.casterCount > list.listedCount) {
        text.AppendFormat("and {} more\n", list.casterCount - list.listedCount);
    }

    if (gone != 0) {
        text.AppendFormat("{} have been removed since they were counted\n", gone);
    }

    text.AppendFormat("{} idle Movable meshes, {} caster and shadow view pairs redrawn every "
                      "frame\n",
                      list.casterCount, list.drawCount);
    auto written = text.Status();
    return written ? context.Write(text.View()) : Move(written);
}

constinit cvar::ConsoleCommand ListIdleMovablesCommand =
    cvar::Command<&RunListIdleMovables>("render.shadow.list_idle_movables")
        .Help("Print the Movable meshes that have not moved but are redrawn into cached local "
              "shadows every frame, in the world that started last");

// 마지막에 시작한 것이다. 설정 문맥은 스레드 하나가 쓰므로 목록도 스레드마다 둔다.
constinit thread_local RenderSceneCommandTarget* t_lastRenderSceneTarget = nullptr;

void PointIdleMovableCommandsAt(const RenderSceneCommandTarget& target) noexcept {
    const auto bound = target.settings->BindCommand(ListIdleMovablesCommand, *target.scene);
    // 이 모듈의 설정을 등록하지 않은 문맥에는 명령이 없다(도구와 시험).
    if (!bound && bound.Error() != ErrorCode::NotFound) {
        Log::Warning(LogIdleMovableCommands,
                     "render.shadow.list_idle_movables is not available: {Error}",
                     ErrorCodeName(bound.Error()));
    }
}

} // namespace

Result<void> RegisterIdleMovableCommands(config::ConfigContext& context) noexcept {
    if constexpr (render::IdleMovableShadowsEnabled) {
        return context.Register(ListIdleMovablesCommand);
    } else {
        return Result<void>::Success();
    }
}

void BindIdleMovableCommands(const World& world, RenderSceneCommandTarget& target) noexcept {
    if (!render::IdleMovableShadowsEnabled || world.Settings() == nullptr ||
        world.Kind() == WorldKind::Preview) {
        return;
    }

    target.settings = world.Settings();
    target.previous = t_lastRenderSceneTarget;
    t_lastRenderSceneTarget = &target;
    PointIdleMovableCommandsAt(target);
}

void UnbindIdleMovableCommands(RenderSceneCommandTarget& target) noexcept {
    if (target.settings == nullptr) {
        return;
    }

    config::ConfigContext& settings = *target.settings;
    RenderSceneCommandTarget** link = &t_lastRenderSceneTarget;
    while (*link != &target) {
        link = &(*link)->previous;
    }

    *link = target.previous;
    target.settings = nullptr;
    target.previous = nullptr;
    (void)settings.UnbindCommand(ListIdleMovablesCommand, *target.scene);
    for (const RenderSceneCommandTarget* left = t_lastRenderSceneTarget; left != nullptr;
         left = left->previous) {
        if (left->settings == &settings) {
            PointIdleMovableCommandsAt(*left);
            return;
        }
    }
}

} // namespace rocks::detail
