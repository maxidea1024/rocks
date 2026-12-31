#include "PerceptionDebuggerCategory.h"

#include "DebuggerObjects.h"

#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr usize StimulusTextBytes = 256;
constexpr float StimulusRadius = 30.0f;
constexpr Vec3d StimulusOffset(0.0, 0.0, 30.0);

// 대상의 perception component다. AiController에 걸린 것, 대상의 것, Controller의 것 차례로 찾는다.
ObjectHandle FindPerception(World& world, ObjectHandle target) noexcept {
    const auto own =
        world.With<AiController>(AiControllerOf(world, target), [](AiController& value) noexcept {
            return value.PerceptionComponent();
        });
    // component만 파괴되면 AiController에는 옛 handle이 남는다.
    if (own &&
        world.With<AiPerceptionComponent>(own.Value(), [](AiPerceptionComponent&) noexcept {})) {
        return own.Value();
    }

    const ObjectHandle found = world.FindComponent<AiPerceptionComponent>(target);
    return found.IsNull() ? world.FindComponent<AiPerceptionComponent>(ControllerOf(world, target))
                          : found;
}

} // namespace

PerceptionDebuggerCategory::PerceptionDebuggerCategory(Allocator& allocator) noexcept
    : actors_(allocator) {
}

void PerceptionDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                         GameplayDebuggerReport& out) noexcept {
    World& world = context.world;
    const auto* const system = FindActiveAiSubsystem<AiPerceptionSystem>(world);
    const ObjectHandle component = FindPerception(world, context.target);
    if (system == nullptr || component.IsNull()) {
        out.Line().Text("Perception component: ").Value("none");
        return;
    }

    (void)world.With<AiPerceptionComponent>(component, [&](AiPerceptionComponent& value) noexcept {
        DrawStimuli(world, *system, value, out);
        for (const InstancedStruct<AiSenseConfig>& config : value.sensesConfig) {
            system->DescribeConfigTo(config, value, out);
        }
    });
}

void PerceptionDebuggerCategory::DrawStimuli(World& world, const AiPerceptionSystem& system,
                                             const AiPerceptionComponent& perception,
                                             GameplayDebuggerReport& out) noexcept {
    actors_.Clear();
    if (auto known = perception.KnownPerceivedActors(Name(), actors_); !known) {
        out.Line().Colored(Color::Red(), "Not enough memory to list the known actors");
        return;
    }

    for (const ObjectHandle actor : actors_) {
        const AiActorPerceptionInfo* const info = perception.ActorInfo(actor);
        const auto location =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
        if (info == nullptr || !location) {
            continue;
        }

        for (const AiStimulus& stimulus : info->lastSensedStimuli) {
            const AiSenseConfig* const config = perception.SenseConfig(stimulus.type);
            if (!stimulus.IsValid() || stimulus.IsExpired() || config == nullptr) {
                continue;
            }

            char buffer[StimulusTextBytes];
            FixedStringBuilder text(buffer);
            text.AppendFormat("{}: {:.2f} age: {:.2f}", system.SenseText(stimulus.type),
                              stimulus.strength, stimulus.Age());
            out.AddPoint(stimulus.stimulusLocation + StimulusOffset, StimulusRadius,
                         config->debugColor, text.View());
            out.AddSegment(stimulus.receiverLocation, stimulus.stimulusLocation,
                           config->debugColor);
            out.AddSegment(location.Value(), stimulus.stimulusLocation, Color::Black());
        }
    }
}

} // namespace rocks::detail
