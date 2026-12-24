#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MeshTools/Clothing/ClothPaintOps.h>
#include <MeshTools/Clothing/ClothPaintTopology.h>

namespace rocks {

struct ClothWeightMap;
struct ClothingLod;

} // namespace rocks

namespace rocks::editor {

// 칠할 천 LOD의 사본이다(Docs/Design/MeshEditor 14.7절 2): 시뮬레이션 메시의 위치·삼각형·이웃과
// 고른 마스크의 값. 위치는 컴포넌트 공간이고 미리보기의 기준 자세다. 값 타입이다(동기화 없음).
//
// 사용 예:
//   ClothPaintMesh mesh(allocator);
//   if (auto read = mesh.Assign(lod, lod.weightMaps[mask]); !read) { ... }
//   const auto hit = TraceClothPaint(mesh.Surface(), origin, direction);
class ClothPaintMesh final {
public:
    explicit ClothPaintMesh(Allocator& allocator) noexcept
        : positions_(allocator), indices_(allocator), values_(allocator), topology_(allocator) {
    }

    // lod와 mask의 값을 옮긴다. 오류: 값 수가 정점 수와 다르거나 삼각형이 잘못됨 InvalidArgument,
    // 할당 실패. 실패하면 앞 내용이 그대로다.
    Result<void> Assign(const ClothingLod& lod, const ClothWeightMap& mask) noexcept;

    void Clear() noexcept;

    ClothPaintSurface Surface() const noexcept {
        return {.positions = positions_.View(), .indices = indices_.View()};
    }

    // 마스크 값이다(길이 = 정점 수).
    Span<const float> Values() const noexcept {
        return values_.View();
    }

    const ClothPaintTopology& Topology() const noexcept {
        return topology_;
    }

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(positions_.Size());
    }

private:
    Array<Vec3> positions_;
    Array<uint32> indices_;
    Array<float> values_;
    ClothPaintTopology topology_;
};

} // namespace rocks::editor
