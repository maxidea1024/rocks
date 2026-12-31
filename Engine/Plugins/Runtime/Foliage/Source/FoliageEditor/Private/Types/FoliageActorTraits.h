#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageTypeActor.h>

namespace rocks {

// 놓인 Actor를 다시 만들어야 하는지를 정하는 값이다(Docs/Design/Foliage 11.10절). 나머지 값은
// 앞으로 놓을 때만 쓰므로 고쳐도 레벨은 그대로다.
struct FoliageActorTraits {
    TypeId actorClass{};
    bool attachToBase = false;
    bool staticMeshOnly = false;

    static FoliageActorTraits Of(const FoliageTypeActor& type) noexcept {
        return {type.actorClass.Id(), type.attachToBase, type.staticMeshOnly};
    }

    bool operator==(const FoliageActorTraits&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
