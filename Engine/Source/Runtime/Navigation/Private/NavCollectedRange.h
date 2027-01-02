#pragma once

#include <Base/Types.h>
#include <Navigation/NavGeometry.h>
#include <Object/ObjectHandle.h>

namespace rocks::navigation {

// 한 요소가 수집 geometry에 낸 범위다(색인 상자).
struct NavCollectedRange {
    ObjectHandle handle;
    usize firstVertex = 0;
    usize vertexEnd = 0;
    usize firstIndex = 0;
    usize indexEnd = 0;
    usize firstModifier = 0;
    usize modifierEnd = 0;
    usize firstHeightfield = 0;
    usize heightfieldEnd = 0;
    usize firstInstanced = 0;
    usize instancedEnd = 0;
    usize firstFillMask = 0;
    usize fillMaskEnd = 0;
};

// geometry 끝을 범위의 시작으로 잡는다.
inline NavCollectedRange BeginRange(ObjectHandle handle, const NavGeometry& geometry) noexcept {
    NavCollectedRange range;
    range.handle = handle;
    range.firstVertex = geometry.vertices.Size();
    range.firstIndex = geometry.indices.Size();
    range.firstModifier = geometry.modifiers.Size();
    range.firstHeightfield = geometry.heightfields.Size();
    range.firstInstanced = geometry.instancedSurfaces.Size();
    range.firstFillMask = geometry.fillMasks.Size();
    return range;
}

// geometry 끝을 범위의 끝으로 잡는다.
inline void EndRange(NavCollectedRange& range, const NavGeometry& geometry) noexcept {
    range.vertexEnd = geometry.vertices.Size();
    range.indexEnd = geometry.indices.Size();
    range.modifierEnd = geometry.modifiers.Size();
    range.heightfieldEnd = geometry.heightfields.Size();
    range.instancedEnd = geometry.instancedSurfaces.Size();
    range.fillMaskEnd = geometry.fillMasks.Size();
}

} // namespace rocks::navigation
