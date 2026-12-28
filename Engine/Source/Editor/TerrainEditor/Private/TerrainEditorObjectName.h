#pragma once

#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>
#include <World/World.h>

namespace rocks {

// 로그에 적을 object의 이름이다. 사라졌으면 비었다.
inline String TerrainEditorObjectName(World& world, ObjectHandle object) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        name.Clear();
    }

    return name;
}

} // namespace rocks
