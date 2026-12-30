#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <World/World.h>

namespace rocks {

// component의 병합 높이 평면을 function(Span<const uint16>)에 넘긴다. 빌릴 수 없거나 편집 소스가
// 없거나 평면 크기가 vertexCount가 아니면 부르지 않고 거짓이다.
template <typename Function>
bool TerrainGroupReadHeights(World& world, ObjectHandle component, usize vertexCount,
                             Function&& function) noexcept {
    auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        if (data == nullptr || data->merged.heights.Size() != vertexCount) {
            return false;
        }

        function(data->merged.heights.View());
        return true;
    });
    return read && read.Value();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
