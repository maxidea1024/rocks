#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <AssetRuntime/AssetManager.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Actors/FoliageActorProbe.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <Meta/TypeSchema.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 식생 모드가 아는 타입 하나다(FoliageToolTypes).
struct FoliageToolType {
    SoftObjectRef<FoliageType> type{FoliageAllocator()};
    // 붓이 이 타입을 다루는지다.
    bool isEnabled = true;
    // 열린 레벨에 놓인 수다(FoliageToolTypes::Refresh).
    usize placed = 0;
    // 액터를 놓는 타입(FoliageTypeActor)인지다. 한 번도 읽지 못했으면 거짓이다.
    bool isActor = false;
    // 놓인 액터 식생 가운데 에셋의 지금 값과 어긋난 수다(CountStaleFoliageActors).
    usize staleActors = 0;
    // 마지막으로 읽은 놓는 규칙과 모양이다. 아직 읽지 못했으면 비었다.
    Optional<FoliagePaintType> paint;
    // 값을 읽어야 하는지다. 읽지 못한 까닭이 NotReady면 참으로 남는다.
    bool isStale = true;
    // 마지막에 읽지 못한 까닭이다. 읽었으면 None이다.
    ErrorCode problem = ErrorCode::NotReady;

    // --- FoliageToolTypes만 쓴다.

    // staleActors를 다시 세야 하는지다.
    bool checksActors = true;

    // 쿠킹한 판을 읽는 요청의 끝이다. 요청보다 오래 살 수 있어 나눠 쥔다.
    struct LoadEnd {
        // 끝날 때까지 NotReady다.
        ErrorCode failure = ErrorCode::NotReady;
    };

    // 팔레트에 있거나 놓인 것이 있는지다. Refresh가 거짓인 것을 뺀다.
    bool isListed = false;
    // 메시 타입의 쿠킹한 판을 메모리에 붙잡는다.
    LoadTicket ticket;
    SharedPtr<LoadEnd> loadEnd;
    // 액터 타입의 크기를 재는 Actor와 그 클래스다.
    UniquePtr<FoliageActorProbe> probe;
    TypeId probedClass{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
