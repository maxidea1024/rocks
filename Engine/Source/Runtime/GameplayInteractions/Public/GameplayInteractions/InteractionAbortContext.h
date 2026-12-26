#pragma once

#include <GameplayInteractions/InteractionAbortReason.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상호작용 tree의 문맥 data `AbortContext`다(UE FGameplayInteractionAbortContext —
// Docs/Design/SmartObject 6.1절). 나가는 노드가 왜 나가는지 여기서 읽는다.
ROCKS_STRUCT(ScriptType)
struct InteractionAbortContext {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient) InteractionAbortReason reason = InteractionAbortReason::None;
};

} // namespace rocks
