// Load로 하는 삼선형 표본이다(샘플러 없이 — 장치마다 같은 결과, Load 여덟). uvw는 [0, 1] 텍스처 좌표이고
// 가장자리는 자른다(clamp). 하늘 LUT(Sky/SkyAtmosphereBase.rsh)와 볼륨 안개(Fog/VolumetricFogCommon.rsh)가 쓴다.
#ifndef ROCKS_TEXTURE_LOAD_FILTER_RSH
#define ROCKS_TEXTURE_LOAD_FILTER_RSH

float4 LoadTrilinear3D(Texture3D<float4> volume, uint3 size, float3 uvw) {
    const float3 position = uvw * float3(size) - 0.5;
    const float3 base = floor(position);
    const float3 fraction = position - base;
    const int3 maximum = int3(size) - 1;
    const int3 p0 = clamp(int3(base), int3(0, 0, 0), maximum);
    const int3 p1 = clamp(int3(base) + 1, int3(0, 0, 0), maximum);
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

#endif
