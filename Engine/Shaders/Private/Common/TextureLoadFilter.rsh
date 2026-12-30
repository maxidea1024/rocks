// Load로 하는 삼선형 표본이다(샘플러 없이 — 장치마다 같은 결과, Load 여덟). uvw는 [0, 1] 텍스처 좌표이고
// 가장자리는 자른다(clamp). 하늘 LUT(Sky/SkyAtmosphereBase.rsh)와 볼륨 안개(Fog/VolumetricFogCommon.rsh)가 쓴다.
#ifndef ROCKS_TEXTURE_LOAD_FILTER_RSH
#define ROCKS_TEXTURE_LOAD_FILTER_RSH

// sliceOffset은 size 범위 안에서 자른 z 번호에 더할 slice 수다(한 3D 텍스처에 같은 크기 볼륨 둘을 z로
// 이어 둔 경우 — Renderer 44.5f절 VC6a2 Mie·Rayleigh 분리 AP 볼륨).
float4 LoadTrilinear3DSlices(Texture3D<float4> volume, uint3 size, float3 uvw, uint sliceOffset) {
    const float3 position = uvw * float3(size) - 0.5;
    const float3 base = floor(position);
    const float3 fraction = position - base;
    const int3 maximum = int3(size) - 1;
    const int3 offset = int3(0, 0, int(sliceOffset));
    const int3 p0 = clamp(int3(base), int3(0, 0, 0), maximum) + offset;
    const int3 p1 = clamp(int3(base) + 1, int3(0, 0, 0), maximum) + offset;
    const float4 front =
        lerp(lerp(volume.Load(int4(p0.x, p0.y, p0.z, 0)), volume.Load(int4(p1.x, p0.y, p0.z, 0)), fraction.x),
             lerp(volume.Load(int4(p0.x, p1.y, p0.z, 0)), volume.Load(int4(p1.x, p1.y, p0.z, 0)), fraction.x),
             fraction.y);
    const float4 back =
        lerp(lerp(volume.Load(int4(p0.x, p0.y, p1.z, 0)), volume.Load(int4(p1.x, p0.y, p1.z, 0)), fraction.x),
             lerp(volume.Load(int4(p0.x, p1.y, p1.z, 0)), volume.Load(int4(p1.x, p1.y, p1.z, 0)), fraction.x),
             fraction.y);
    return lerp(front, back, fraction.z);
}

float4 LoadTrilinear3D(Texture3D<float4> volume, uint3 size, float3 uvw) {
    return LoadTrilinear3DSlices(volume, size, uvw, 0u);
}

#endif
