#pragma once

#include "AnimationGraphLayerPlace.h"

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 도는 판에 있는 부르는 노드 하나다(AnimationGraphPreviewValues::CollectPlayed).
struct AnimationGraphPlayedCall {
    AnimationGraphLayerPlace place;
    // 전체 경로다("Upper/Aim"). 문서의 pool 것이다.
    Name path;
    bool isLayer = false;
    // 컴포넌트에 줄 그래프와 그 묶음이다. 고르지 않았으면 null과 0이다.
    AssetId graph{};
    uint32 chosen = 0;
    // 이 자리에 보일 고른 그래프의 묶음이다. 0이면 기본 그래프다. 거절된 것이면 chosen과 다르다.
    uint32 shown = 0;
    // 새로 넣는 그래프 안의 노드다. 앞의 판이 없으므로 지금 문서의 것으로 본다.
    bool isNew = false;
    // shown의 묶음에 그래프를 새로 넣는다.
    bool putsGraph = false;
};

} // namespace rocks::editor
