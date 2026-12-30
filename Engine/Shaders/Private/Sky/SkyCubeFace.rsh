// cube face 방향 공용 식이다(Docs/Design/Renderer 30.2절 RS7a1·44.5f절 VC6d1 — UE GetCubemapVector). sky light capture
// CS와 실시간 capture 구름 합성 PS가 같은 face 축을 쓴다.
#ifndef ROCKS_SKY_CUBE_FACE_RSH
#define ROCKS_SKY_CUBE_FACE_RSH

// UE GetCubemapVector다(face 0–5 = +X·−X·+Y·−Y·+Z·−Z, scaledUv는 [−1, 1]).
float3 SkyCubemapVector(float2 scaledUv, uint face) {
    if (face == 0u) {
        return float3(1.0, -scaledUv.y, -scaledUv.x);
    }

    if (face == 1u) {
        return float3(-1.0, -scaledUv.y, scaledUv.x);
    }

    if (face == 2u) {
        return float3(scaledUv.x, 1.0, scaledUv.y);
    }

    if (face == 3u) {
        return float3(scaledUv.x, -1.0, -scaledUv.y);
    }

    if (face == 4u) {
        return float3(scaledUv.x, -scaledUv.y, 1.0);
    }

    return float3(-scaledUv.x, -scaledUv.y, -1.0);
}

#endif // ROCKS_SKY_CUBE_FACE_RSH
