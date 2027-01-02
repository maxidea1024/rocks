#pragma once

#include <Shared/PolyteLayout.h>

// 셰이더의 그룹 하나가 함께 그리는 삼각형 묶음이다(Docs/Design/Polyte 13.4.1절).
namespace rocks::polyte_build {

// corners[first]부터 count개의 삼각형을 차례대로 나누고 묶음마다 body(삼각형 수)를 부른다. 삼각형이
// 32개가 되거나 서로 다른 정점이 32개를 넘게 되면 새 묶음을 시작한다(UE BuildVertReuseBatches).
template <class Body>
void ForTriangleBatches(const uint8 (*corners)[3], uint32 first, uint32 count,
                        const Body& body) noexcept {
    uint64 used[polyte_layout::PolyteLayoutMaxVertices / 64] = {};
    uint32 vertices = 0;
    uint32 triangles = 0;
    const auto finish = [&]() noexcept {
        body(triangles);
        for (uint64& word : used) {
            word = 0;
        }

        vertices = 0;
        triangles = 0;
    };

    for (uint32 index = first; index < first + count; ++index) {
        const auto isNew = [&](uint32 corner) noexcept {
            const uint32 vertex = corners[index][corner];
            return (used[vertex / 64] >> (vertex % 64) & 1) == 0;
        };
        const uint32 added = (isNew(0) ? 1u : 0u) + (isNew(1) ? 1u : 0u) + (isNew(2) ? 1u : 0u);
        if (vertices + added > polyte_layout::PolyteBatchMaxVertices) {
            finish();
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            if (isNew(corner)) {
                const uint32 vertex = corners[index][corner];
                used[vertex / 64] |= uint64{1} << (vertex % 64);
                ++vertices;
            }
        }

        ++triangles;
        if (triangles == polyte_layout::PolyteBatchMaxTriangles) {
            finish();
        }
    }

    if (triangles != 0) {
        finish();
    }
}

} // namespace rocks::polyte_build
