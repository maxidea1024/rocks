#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageTypeActor.h>

namespace rocks {

// 놓인 Actor를 다시 만들어야 하는지를 정하는 값이다(Docs/Design/Foliage 11.10절). 나머지 값은
// 앞으로 놓을 때만 쓰므로 고쳐도 레벨은 그대로다.
//
// 타입 에셋은 World와 다른 Registry에 있다. 에셋을 읽는 범위(ObjectAccessScope) 안에서는 World의
// Actor를 기록하며 만들 수 없으므로, 그 안에서 이 값만 옮겨 적고 범위를 닫은 뒤에 쓴다.
//
// 사용 예:
//   FoliageActorTraits traits;
//   {
//       ObjectAccessScope scope(source.registry->OwnerAccess());
//       ... traits = FoliageActorTraits::Of(type); ...
//   }
//   auto renewed = RespawnFoliageActors(world, bushRef, traits, sink);
struct FoliageActorTraits {
    TypeId actorClass{};
    bool attachToBase = false;
    bool staticMeshOnly = false;

    static FoliageActorTraits Of(const FoliageTypeActor& type) noexcept {
        return {type.actorClass.Id(), type.attachToBase, type.staticMeshOnly};
    }

    bool HasClass() const noexcept {
        return !(actorClass == TypeId{});
    }

    // 놓은 식생마다 Actor가 있는 타입인지다(FoliageTypeActor::PlacesActors).
    bool PlacesActors() const noexcept {
        return !staticMeshOnly;
    }

    bool operator==(const FoliageActorTraits&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
