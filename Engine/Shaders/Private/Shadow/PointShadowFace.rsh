// point와 rect 광원의 그림자 면을 고른다.
#pragma once

// point 그림자 면 번호다(광원 → 표본 방향의 주축 — 면 순서 −X, +X, −Y, +Y, −Z, +Z, MakePointFaceShadow).
uint PointShadowFace(float3 direction) {
    const float3 magnitude = abs(direction);
    uint face;
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) {
        face = direction.x > 0.0 ? 1u : 0u;
    } else if (magnitude.y >= magnitude.z) {
        face = direction.y > 0.0 ? 3u : 2u;
    } else {
        face = direction.z > 0.0 ? 5u : 4u;
    }

    return face;
}
