#pragma once

#include "AnimationGraphLayerPlace.h"

#include <Object/AssetId.h>

namespace rocks::editor {

// 컴포넌트가 받지 않은 고름이다. 그 자리에는 앞의 그래프가 돈다.
struct AnimationGraphHeldLayer {
    AnimationGraphLayerPlace place;
    AssetId graph{};
};

} // namespace rocks::editor
