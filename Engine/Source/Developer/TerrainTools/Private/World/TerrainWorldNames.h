#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <World/World.h>

namespace rocks {

// 로그에 쓰는 객체 이름이다(Docs/Design/Terrain 2.7절 TN2d1 세부 — component 이름·칸 키 Error
// 로그). 읽지 못하면 빈 문자열이다(로그는 칸 키도 남긴다).
inline String TerrainWorldObjectName(World& world, ObjectHandle object) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        name.Clear();
    }

    return name;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
