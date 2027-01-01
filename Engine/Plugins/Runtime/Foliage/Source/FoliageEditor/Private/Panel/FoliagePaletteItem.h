#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Meta/TypeSchema.h>
#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

// 팔레트의 줄 하나가 보이는 것이다(FoliagePaletteItems).
struct FoliagePaletteItem {
    AssetId type;
    // 팔레트가 사는 동안 타입마다 바뀌지 않는다. 0이 아니다.
    uint64 key = 0;
    // 에셋의 이름이다. 없는 에셋이면 비었다.
    String name{FoliageAllocator()};
    // 에셋의 클래스다. 없는 에셋이면 0이다.
    TypeId assetClass{};
    // 손으로 놓은 수다.
    usize placed = 0;
    // 볼륨이 심은 수다. placed에 들지 않는다.
    usize grown = 0;
    // 에셋의 값과 어긋난 액터의 수다.
    usize staleActors = 0;
    bool isEnabled = true;
    bool isActor = false;
    // 저장하지 않은 것이 있다.
    bool isDirty = false;
    // 값이 틀렸거나 에셋이 없어 칠할 수 없다.
    bool isBroken = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
