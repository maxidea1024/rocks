#include "PerceptionSystemDebuggerCategory.h"

#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSense.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/World.h>

namespace rocks::detail {

void PerceptionSystemDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                               GameplayDebuggerReport& out) noexcept {
    const auto* const system = FindActiveAiSubsystem<AiPerceptionSystem>(context.world);
    if (system == nullptr) {
        out.Line().Text("Perception system: ").Value("none");
        return;
    }

    out.Line().Value(static_cast<uint64>(system->ListenerCount())).Text(" Listeners");
    for (usize index = 0; index < system->SenseTypeCount(); ++index) {
        // 아직 아무도 쓰지 않은 감각은 만들어지지 않았다.
        if (const AiSense* const sense = system->SenseInstance(static_cast<AiSenseId>(index))) {
            sense->DescribeTo(out);
        }
    }
}

} // namespace rocks::detail
