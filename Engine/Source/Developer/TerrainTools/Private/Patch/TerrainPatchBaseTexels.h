#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>

namespace rocks {

// 패치 텍스처의 texel마다 읽을 component를 정한다(Docs/Design/Terrain 15.9절). component를 하나씩
// 병합하면서 그 component의 texel만 읽게 묶는다.
//
// 자리가 component 안이면 그것이다. 빈 칸이면 지형의 경계로 자른 자리에서 가장 가까운 component의
// 가장 가까운 점을 읽는다.
//
// 사용 예:
//   auto texels = TerrainPatchBaseTexels::Make(uv, size, keys, quads);
//   texels.Value().ForEach(component, [&](usize texel, const Vec2d& local) noexcept { ... });
class TerrainPatchBaseTexels {
public:
    // uv는 정점 → 텍스처 uv이고 되돌릴 수 있어야 한다. keys는 component의 칸이다(하나 이상).
    // 오류: keys가 비었으면 NotFound, 할당 실패.
    static Result<TerrainPatchBaseTexels> Make(const TerrainPatchUvMapping& uv, IntVec2 size,
                                               Span<const IntVec2> keys,
                                               int32 componentSizeQuads) noexcept;

    // component번에서 읽는 texel이 있는지다.
    bool IsUsed(usize component) const noexcept {
        return starts_[component] != starts_[component + 1];
    }

    // 빈 칸에 놓인 texel의 수다.
    usize OutsideCount() const noexcept {
        return outsideCount_;
    }

    // component번에서 읽는 texel마다 visit(texel 번호, component 안의 정점 자리)를 부른다. 자리는
    // 0부터 componentSizeQuads까지다.
    template <class Visit>
    void ForEach(usize component, Visit&& visit) const noexcept {
        for (uint32 at = starts_[component]; at < starts_[component + 1]; ++at) {
            const uint32 texel = order_[at];
            visit(static_cast<usize>(texel), LocalOf(texel, component));
        }
    }

private:
    TerrainPatchBaseTexels(const TerrainPatchUvMapping& uv, IntVec2 size,
                           int32 componentSizeQuads) noexcept;

    Vec2d VertexOf(uint32 texel) const noexcept;
    Vec2d LocalOf(uint32 texel, usize component) const noexcept;

    TerrainPatchUvMapping uv_;
    IntVec2 size_;
    double quads_ = 1.0;
    Array<IntVec2> keys_{TerrainAllocator()};
    // component번의 texel은 order_의 starts_[component]부터 starts_[component + 1] 앞까지다.
    Array<uint32> starts_{TerrainAllocator()};
    Array<uint32> order_{TerrainAllocator()};
    usize outsideCount_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
