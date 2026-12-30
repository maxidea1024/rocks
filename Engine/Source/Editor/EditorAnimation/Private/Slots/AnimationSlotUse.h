#pragma once

#include "AnimationSlotUseReason.h"

#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 슬롯을 쓰는 컴포지션이나 애니메이션 그래프 하나다.
struct AnimationSlotUse {
    AssetId asset{};
    TypeId type{};
    AnimationSlotUseReason reason = AnimationSlotUseReason::Content;
};

} // namespace rocks::editor
