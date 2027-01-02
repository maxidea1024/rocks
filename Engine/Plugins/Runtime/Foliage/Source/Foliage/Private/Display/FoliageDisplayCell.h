#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

#include "FoliageTypeValues.h"

namespace rocks {

// 묶음 하나를 보이는 컴포넌트 하나다. 한 컴포넌트에 담을 수 있는 수를 넘으면 여럿이 된다.
struct FoliageDisplayPart {
    ObjectHandle component;
    // 보이는 조각(FoliageTypeValues::pieces)의 번호다.
    uint32 piece = 0;
    // 컴포넌트의 인스턴스마다 그 식생의 묶음 안 번호다. 조각의 변환이 여럿이면 같은 번호가
    // 잇따른다.
    Array<uint32> sources{FoliageAllocator()};
#if ROCKS_WITH_EDITOR_DATA
    // 인스턴스마다 그 식생의 번호(FoliageInstance::id)다. 놓은 뒤에 칸의 편집 데이터가 바뀌어도
    // 맞다. 쿠킹한 칸이면 비어 있다.
    Array<uint32> ids{FoliageAllocator()};
#endif
};

enum class FoliageDisplayState : uint8 {
    // 놓은 식생이 없어 타입을 읽지 않았다. 쿠킹한 레벨은 Actor 타입의 묶음을 비워 둔다.
    Empty,
    // 타입 에셋을 읽는 중이다.
    Loading,
    Ready,
    // Actor를 놓는 타입이다. 레벨에 있는 Actor가 스스로 보인다.
    Actors,
    // 타입이 비었거나 읽지 못했다. 보이지 않는다.
    Failed
};

#if ROCKS_WITH_EDITOR_DATA
// 저장된 타입 에셋을 읽은 결과다. 편집하는 값이 보이는 동안 따로 둔다.
struct FoliageCookedType {
    FoliageDisplayState state = FoliageDisplayState::Empty;
    SharedPtr<const FoliageTypeValues> values;
    // state가 Failed일 때의 까닭이다.
    FoliageTypeReadFailure failure;
};
#endif

// 칸의 묶음 하나다. 번호는 칸의 타입 표와 같다.
struct FoliageDisplayBlock {
    AssetId type;
    FoliageDisplayState state = FoliageDisplayState::Empty;
    // 보이는 값이다. Actors나 Failed가 된 묶음에 남아 있으면 다음 Tick이 컴포넌트와 함께 지운다.
    // Loading에서는 그때까지 보이던 값이다.
    SharedPtr<const FoliageTypeValues> values;
#if ROCKS_WITH_EDITOR_DATA
    FoliageCookedType cooked;
#endif
    bool hasCollision = false;
    // 인스턴스를 다시 놓아야 한다.
    bool isStale = false;
    // 타입의 값이 바뀌어 컴포넌트도 새로 만들어야 한다.
    bool needsNewParts = false;
    // 만든 때의 FoliageCellComponent::BlockRevision이다.
    uint64 revision = 0;
#if ROCKS_WITH_EDITOR_DATA
    // 마지막에 놓은 판이다. 놓은 적이 없으면 0이다.
    uint64 placedRevision = 0;
    // 컴포넌트의 BakedInstanceOrigin을 다시 써야 한다. 칠하는 동안은 해시를 비워 두고, 판이 한
    // Tick 동안 그대로면 쓴다(Docs/Design/Ignis 14.8.12절).
    bool needsOrigins = false;
#endif
    Array<FoliageDisplayPart> parts{FoliageAllocator()};

    // 충돌이나 길찾기로 게임의 결과를 바꾸는지다.
    bool AffectsPlay() const noexcept {
        return hasCollision || (values && values->IsAlwaysNavigable());
    }

    // foliage.density_scale을 따르는지다. 게임의 결과를 바꾸는 식생은 서버와 클라이언트가
    // 달라지므로 따르지 않는다.
    bool ScalesDensity() const noexcept {
        return state == FoliageDisplayState::Ready && values->ScalesDensity(hasCollision);
    }
};

// 등록된 칸 하나다.
struct FoliageDisplayCell {
    // FoliageCellComponent다.
    ObjectHandle component;
    // FoliageDisplayActor다. 첫 컴포넌트를 만들 때 생긴다.
    ObjectHandle actor;
    // 칸의 지금 상태이고 표시 Actor에 옮긴 값이다.
    Transform placed;
    bool isHiddenInGame = false;
    bool isVisible = true;
    bool isHiddenInEditor = false;
    // foliage.discard_on_load를 본 적이 있는지와 그 답이다. 읽은 뒤에 바꾼 값은 듣지 않는다.
    bool isDiscardKnown = false;
    bool discardsOnLoad = false;
#if ROCKS_WITH_EDITOR_DATA
    // 마지막에 본 FoliageCellComponent::ActorsRevision이다.
    uint64 actorsRevision = 0;
#endif
    Array<FoliageDisplayBlock> blocks{FoliageAllocator()};
};

} // namespace rocks
