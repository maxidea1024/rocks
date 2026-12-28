// 경로가 지나는 대기와 행성의 땅이다(Docs/Design/RayScene 13.3·13.4절, UE Volume/PathTracingAtmosphere.ush). 계수는 1/km, 길이는
// km다. 광선만 카메라에 상대적인 world(cm)로 받는다.
//
// 행성의 반지름은 float로 0.5 m까지만 나뉘므로 반지름끼리 빼지 않는다. 카메라의 |C|² − R²를 CPU가 double로 구하고, 광선 위의
// 자리에서는 거기에 더한 값(heightTerm)으로 고도를 구한다.
//
// 사용 예:
//   const PathAtmosphere air = LoadPathAtmosphere(pathTracingVolumes);
//   const PathAtmosphereRay ray = MakePathAtmosphereRay(air, start, direction);
//   const float2 span = PathAtmosphereSpan(air, ray);
//   const float3 depth = PathAtmosphereDepth(air, ray, span.x, span.y);
#pragma once

#include "/Engine/Shared/RaySceneLayout.h"

static const float PathKilometer = 1.0e5;
// 이 거리(km)는 닿지 않는다는 뜻이다.
static const float PathNoDistance = 1.0e30;
// 지수 분포를 밀도가 e의 이만큼 제곱으로 줄어드는 데서 자른다.
static const float PathAtmosphereTail = 12.0;
// Gauss-Legendre 점과 무게다. 구간은 [0, 1]이다.
static const float2 PathAtmospherePoints8[8] = {
    float2(0.019855072, 0.050614268), float2(0.101666761, 0.111190517), float2(0.237233795, 0.156853323),
    float2(0.408282679, 0.181341892), float2(0.591717321, 0.181341892), float2(0.762766205, 0.156853323),
    float2(0.898333239, 0.111190517), float2(0.980144928, 0.050614268)};
static const float2 PathAtmospherePoints4[4] = {float2(0.069431844, 0.173927423), float2(0.330009478, 0.326072577),
                                                float2(0.669990522, 0.326072577), float2(0.930568156, 0.173927423)};

struct PathAtmosphere {
    // 행성의 중심에서 카메라까지다.
    float3 camera;
    // 카메라의 |C|² − R²다.
    float cameraTerm;
    float radius;
    float mieG;
    // 대기의 끝의 r² − R²다.
    float topTerm;
    float3 rayleigh;
    float rayleighFalloff;
    float3 mieScattering;
    float mieFalloff;
    float3 mieExtinction;
    float3 absorption;
    // 오존이 가장 많은 고도와, 그 아래와 위에서 밀도의 기울기와 절편이다.
    float tip;
    float4 tent;
    float3 groundAlbedo;
};

// 광선 하나다. heightTerm은 시작의 |o|² − R², toward는 o · 방향이다.
struct PathAtmosphereRay {
    float3 origin;
    float3 direction;
    float heightTerm;
    float toward;
};

PathAtmosphere LoadPathAtmosphere(ByteAddressBuffer volumes) {
    const uint first = PathVolumeAtmosphereRow * 16u;
    const float4 camera = asfloat(volumes.Load4(first));
    const float4 shape = asfloat(volumes.Load4(first + 16u));
    const float4 rayleigh = asfloat(volumes.Load4(first + 32u));
    const float4 mie = asfloat(volumes.Load4(first + 48u));
    const float4 mieExtinction = asfloat(volumes.Load4(first + 64u));
    const float4 absorption = asfloat(volumes.Load4(first + 80u));
    const float4 ground = asfloat(volumes.Load4(first + 112u));
    PathAtmosphere air;
    air.camera = camera.xyz;
    air.cameraTerm = camera.w;
    air.radius = shape.x;
    air.topTerm = shape.y;
    air.mieG = shape.z;
    air.rayleigh = rayleigh.xyz;
    air.rayleighFalloff = rayleigh.w;
    air.mieScattering = mie.xyz;
    air.mieFalloff = mie.w;
    air.mieExtinction = mieExtinction.xyz;
    air.absorption = absorption.xyz;
    air.tip = absorption.w;
    air.tent = asfloat(volumes.Load4(first + 96u));
    air.groundAlbedo = ground.xyz;
    return air;
}

PathAtmosphereRay MakePathAtmosphereRay(PathAtmosphere air, float3 start, float3 direction) {
    const float3 offset = start / PathKilometer;
    PathAtmosphereRay ray;
    ray.origin = air.camera + offset;
    ray.direction = direction;
    ray.heightTerm = air.cameraTerm + dot(2.0 * air.camera + offset, offset);
    ray.toward = dot(ray.origin, direction);
    return ray;
}

// term은 어떤 자리의 r² − R²다.
float PathAltitudeOf(PathAtmosphere air, float term) {
    return term / (sqrt(max(air.radius * air.radius + term, 0.0)) + air.radius);
}

float PathAltitudeAt(PathAtmosphere air, PathAtmosphereRay ray, float along) {
    return PathAltitudeOf(air, ray.heightTerm + along * (2.0 * ray.toward + along));
}

// 땅까지의 거리(cm)다. 구의 안에서 떠나거나 만나지 않으면 PathNoDistance다.
float PathGroundDistance(PathAtmosphereRay ray) {
    const float crossing = ray.toward * ray.toward - ray.heightTerm;
    const bool meets = ray.heightTerm > 0.0 && ray.toward < 0.0 && crossing > 0.0;
    return meets ? ray.heightTerm / (sqrt(crossing) - ray.toward) * PathKilometer : PathNoDistance;
}

// 구에 들어가고 나오는 거리(km)다. 만나지 않으면 끝이 시작보다 작다. term은 시작의 |o|² − r², toward는 o · 방향이다.
float2 PathSphereSpan(float term, float toward) {
    const float crossing = toward * toward - term;
    const float reach = sqrt(max(crossing, 0.0));
    float2 span = float2(0.0, -1.0);
    if (term <= 0.0) {
        span.y = toward > 0.0 ? -term / (reach + toward) : reach - toward;
    } else if (toward < 0.0 && crossing > 0.0) {
        span = float2(term / (reach - toward), reach - toward);
    }

    return span;
}

// 대기에 들어가고 나오는 거리(km)다. 만나지 않으면 끝이 시작보다 작다.
float2 PathAtmosphereSpan(PathAtmosphere air, PathAtmosphereRay ray) {
    return PathSphereSpan(ray.heightTerm - air.topTerm, ray.toward);
}

// 고도마다의 밀도다: Rayleigh, Mie, 오존.
float3 PathAtmosphereDensity(PathAtmosphere air, float altitude) {
    const float height = max(altitude, 0.0);
    const float2 falling = exp(-height * float2(air.rayleighFalloff, air.mieFalloff));
    const float2 side = height < air.tip ? air.tent.xy : air.tent.zw;
    return float3(falling, saturate(side.x * height + side.y));
}

float3 PathAtmosphereExtinction(PathAtmosphere air, float3 density) {
    return air.rayleigh * density.x + air.mieExtinction * density.y + air.absorption * density.z;
}

// 두 고도 사이에서 밀도의 상한이다.
float3 PathAtmosphereDensest(PathAtmosphere air, float lowest, float highest) {
    const float3 low = PathAtmosphereDensity(air, lowest);
    const float3 high = PathAtmosphereDensity(air, highest);
    const float peak = lowest <= air.tip && air.tip <= highest ? PathAtmosphereDensity(air, air.tip).z : 0.0;
    return float3(low.xy, max(max(low.z, high.z), peak));
}

// 고도가 한쪽으로만 커지는 반쪽 광선이다. 행성에 가장 가까운 점에서 past만큼 떨어진 자리에서 시작한다.
struct PathAtmosphereClimb {
    float altitude;
    float past;
    float distance;
    // R + altitude다.
    float radius;
};

// 시작에서 along만큼 가면 높아지는 고도다.
float PathClimbRise(PathAtmosphereClimb climb, float along) {
    const float term = along * (2.0 * climb.past + along);
    return term / (sqrt(climb.radius * climb.radius + term) + climb.radius);
}

// 고도가 rise만큼 높아지는 거리다. 반쪽 광선의 끝을 넘지 않는다.
float PathClimbReach(PathAtmosphereClimb climb, float rise) {
    const float height = max(rise, 0.0);
    const float term = height * (2.0 * climb.radius + height);
    const float along = term / max(sqrt(climb.past * climb.past + term) + climb.past, 1.0e-12);
    return min(along, climb.distance);
}

float PathClimbFalling(PathAtmosphereClimb climb, float falloff) {
    // 땅 아래에서 시작하면 고도 0까지 밀도가 같다.
    const float reach =
        PathClimbReach(climb, max(-climb.altitude, 0.0) + PathAtmosphereTail / max(falloff, 1.0e-6));
    float depth = 0.0;
    [unroll]
    for (uint index = 0u; index < 8u; ++index) {
        const float2 place = PathAtmospherePoints8[index];
        depth += place.y * exp(-max(climb.altitude + PathClimbRise(climb, place.x * reach), 0.0) * falloff);
    }

    return depth * reach;
}

// 밀도가 고도의 일차식인 두 고도 사이다.
float PathClimbLinear(PathAtmosphereClimb climb, float2 side, float lowest, float highest) {
    const float from = PathClimbReach(climb, lowest - climb.altitude);
    const float to = PathClimbReach(climb, highest - climb.altitude);
    float depth = 0.0;
    [unroll]
    for (uint index = 0u; index < 4u; ++index) {
        const float2 place = PathAtmospherePoints4[index];
        const float altitude = climb.altitude + PathClimbRise(climb, lerp(from, to, place.x));
        depth += place.y * saturate(side.x * altitude + side.y);
    }

    return depth * max(to - from, 0.0);
}

// 밀도를 광선 위에서 더한 값(km)이다: Rayleigh, Mie, 오존.
float3 PathClimbColumns(PathAtmosphere air, float altitude, float past, float distance) {
    PathAtmosphereClimb climb;
    climb.altitude = altitude;
    climb.past = past;
    climb.distance = distance;
    climb.radius = air.radius + altitude;
    // 삼각형의 두 끝이다. 기울기가 없으면 끝까지다.
    const float lowest = air.tent.x > 0.0 ? max(-air.tent.y / air.tent.x, 0.0) : 0.0;
    const float highest = air.tent.z < 0.0 ? -air.tent.w / air.tent.z : air.radius;
    return float3(PathClimbFalling(climb, air.rayleighFalloff), PathClimbFalling(climb, air.mieFalloff),
                  PathClimbLinear(climb, air.tent.xy, min(lowest, air.tip), air.tip) +
                      PathClimbLinear(climb, air.tent.zw, air.tip, max(highest, air.tip)));
}

// from과 to(km) 사이의 광학적 두께다. 행성에 가장 가까운 점에서 둘로 나누면 고도가 한쪽으로만 변한다.
float3 PathAtmosphereDepth(PathAtmosphere air, PathAtmosphereRay ray, float from, float to) {
    const float closest = -ray.toward;
    float3 columns = float3(0.0, 0.0, 0.0);
    const float rising = max(from, closest);
    if (to > rising) {
        columns += PathClimbColumns(air, PathAltitudeAt(air, ray, rising), rising - closest, to - rising);
    }

    const float falling = min(to, closest);
    if (from < falling) {
        columns += PathClimbColumns(air, PathAltitudeAt(air, ray, falling), closest - falling, falling - from);
    }

    return PathAtmosphereExtinction(air, columns);
}
