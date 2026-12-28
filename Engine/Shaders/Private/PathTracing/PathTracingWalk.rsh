// 표면 아래의 매질을 걷는다(Docs/Design/RayScene 12.5.2절, UE PathTracingCore.ush ProcessSubsurfaceRandomWalk). 알베도를 되짚는
// 식은 Hyperion(Burley 2015)의 것이고, 면 쪽으로 이끄는 분포는 Dwivedi다(d'Eon, Krivanek, "Zero-Variance Theory for Efficient
// Subsurface Scattering", 2020).
//
// include하기 전에 광선을 쏘는 쪽이 다음을 정의해야 한다.
//   PathWalkHit: found, distanceAlong, normal(앞면 쪽), frontFace를 갖는 구조체
//   PathWalkHit TracePathWalk(float3 start, float3 direction, float reach, inout int interfaces)
//     매질의 끝까지의 광선이다. interfaces는 앞면을 만나면 1을 더하고 뒷면을 만나면 뺀다. 0이 되는 면만 맞은 것이다.
//
// 사용 예:
//   const PathWalkMedium medium = MakePathWalkMedium(color, radius, phaseG, guidingRatio);
//   const PathWalkExit left = WalkPathMedium(medium, entry, weight, random, seed, maxSteps);
//   if (left.found) { ... left.position, left.normal, left.weight ... }
#pragma once

#include "/Engine/Private/Common/HenyeyGreenstein.rsh"
#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/RandomNumbers.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/PathTracing/PathTracingWalkEntry.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"

// 바깥 ÷ 안의 굴절률이다. 되짚은 알베도의 식이 이 값으로 맞춘 것이다.
static const float PathWalkEta = 1.0 / 1.4;
// 두께를 재는 광선의 길이는 가장 긴 평균 자유 경로의 이 배다.
static const float PathWalkThicknessPaths = 10.0;
// 1에서 뺀 난수의 하한이다.
static const float PathWalkSmallestShare = 1.0e-7;

struct PathWalkMedium {
    // 1 cm마다의 소멸 계수와, 소멸 가운데 산란의 비율이다.
    float3 extinction;
    float3 albedo;
    float phaseG;
    // Dwivedi 분포의 ν다(1보다 크다).
    float3 stretch;
    // 이끄는 분포를 고르는 비율이다.
    float guided;
};

// 이끄는 분포가 보는 매질의 모습이다. 판의 앞면은 바깥을 본다.
struct PathWalkSlab {
    float3 origin;
    float3 normal;
    // 0 이하이면 뒷면이 멀어서 앞면으로만 이끈다.
    float thickness;
};

// 매질에 들어온 자리다.
struct PathWalkEntry {
    // 면 위의 점이다.
    float3 position;
    // 바깥을 보는 셰이딩 법선이다.
    float3 normal;
    // 들어가는 광선의 시작을 면 안쪽으로 띄우는 벡터(cm)다.
    float3 inset;
    bool frontFace;
};

struct PathWalkExit {
    bool found;
    float3 position;
    // 바깥을 보는 면 법선이다.
    float3 normal;
    float3 weight;
    PathWalkHit hit;
};

struct PathWalkTurn {
    float3 direction;
    float weight;
};

// color는 표면이 되비출 색, radius는 평균 자유 경로(cm, 0보다 크다)다.
PathWalkMedium MakePathWalkMedium(float3 color, float3 radius, float phaseG, float guidingRatio) {
    const float3 isotropic = 1.0 - exp(color * (-11.43 + color * (15.38 - 13.91 * color)));
    PathWalkMedium medium;
    medium.extinction = 1.0 / radius;
    medium.albedo = isotropic / (1.0 - phaseG * (1.0 - isotropic));
    medium.phaseG = phaseG;
    const float3 bounded = clamp(medium.albedo, 0.001, 0.999);
    medium.stretch = rsqrt(1.0 - pow(bounded, 2.44294 - 0.0215813 * bounded + 0.578637 / bounded));
    // 이끄는 분포는 고른 산란에만 맞는다.
    medium.guided = guidingRatio * (1.0 - pow(saturate(abs(4.0 * phaseG)), 0.0625));
    return medium;
}

// share의 확률로 참이다. 난수를 남은 구간으로 늘려 다시 쓰게 한다.
bool TakePathWalkChoice(float share, inout float random) {
    const bool taken = random < share;
    random = taken ? random / share : (random - share) / (1.0 - share);
    return taken;
}

// channels의 합은 1이다.
uint TakePathWalkChannel(float3 channels, inout float random) {
    uint channel = 2u;
    if (TakePathWalkChoice(channels.x, random)) {
        channel = 0u;
    } else if (TakePathWalkChoice(saturate(channels.y / max(channels.y + channels.z, 1.0e-20)), random)) {
        channel = 1u;
    }

    return channel;
}

// 채널마다 판의 뒷면으로 이끌 비율이다. 가까운 면 쪽이 크다.
float3 PathWalkBackShare(PathWalkMedium medium, PathWalkSlab slab, float3 position) {
    float3 share = float3(0.0, 0.0, 0.0);
    if (slab.thickness > 0.0) {
        const float depth = clamp(dot(slab.origin - position, slab.normal), 0.0, slab.thickness);
        share = 1.0 / (1.0 + exp(medium.extinction * (slab.thickness - 2.0 * depth) / medium.stretch));
    }

    return share;
}

// 다음 산란까지의 거리(cm)다. cosine은 방향과 판의 법선의 cos다.
float SamplePathWalkDistance(PathWalkMedium medium, float3 channels, float cosine, float3 back, float random) {
    const bool guided = TakePathWalkChoice(medium.guided, random);
    const uint channel = TakePathWalkChannel(channels, random);
    const bool backwards = TakePathWalkChoice(back[channel], random);
    const float along = guided ? (backwards ? -cosine : cosine) : 0.0;
    const float extinction = medium.extinction[channel] * (1.0 - along / medium.stretch[channel]);
    return -log(max(1.0 - random, PathWalkSmallestShare)) / extinction;
}

// 걸음 하나의 무게다. scattered면 그 거리에서 산란했고, 아니면 그 거리의 면까지 갔다.
float3 PathWalkTravel(PathWalkMedium medium, float3 channels, float cosine, float3 back, float distanceAlong,
                      bool scattered) {
    const float3 extinction = medium.extinction;
    const float3 slope = cosine / medium.stretch;
    const float3 front = extinction * (1.0 - slope);
    const float3 rear = extinction * (1.0 + slope);
    const float3 passed = exp(-extinction * distanceAlong);
    float3 plain = passed;
    float3 toFront = exp(-front * distanceAlong);
    float3 toBack = exp(-rear * distanceAlong);
    if (scattered) {
        plain *= extinction;
        toFront *= front;
        toBack *= rear;
    }

    const float pdf = dot(channels, lerp(plain, lerp(toFront, toBack, back), medium.guided));
    return pdf > 0.0 ? plain * (scattered ? medium.albedo : float3(1.0, 1.0, 1.0)) / pdf : float3(0.0, 0.0, 0.0);
}

// 판의 법선과의 cos가 cosine인 방향을 이끄는 분포가 고를 확률이다.
float PathWalkGuidedPdf(PathWalkMedium medium, float3 channels, float3 back, float cosine) {
    const float3 range = log((medium.stretch + 1.0) / (medium.stretch - 1.0)) * TwoPi;
    const float3 toFront = 1.0 / ((medium.stretch - cosine) * range);
    const float3 toBack = 1.0 / ((medium.stretch + cosine) * range);
    return dot(channels, lerp(toFront, toBack, back));
}

// axis를 z로 보는 방향을 world로 옮긴다.
float3 PathWalkDirectionAround(float3 axis, float3 local) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(axis, tangent, bitangent);
    return normalize(tangent * local.x + bitangent * local.y + axis * local.z);
}

// 산란한 뒤의 방향이다. 위상 함수와 이끄는 분포를 섞어 고른다.
PathWalkTurn SamplePathWalkTurn(PathWalkMedium medium, float3 channels, float3 back, float3 slabNormal,
                                float3 direction, float2 random) {
    PathWalkTurn turn;
    [branch]
    if (TakePathWalkChoice(medium.guided, random.x)) {
        const uint channel = TakePathWalkChannel(channels, random.x);
        const bool backwards = TakePathWalkChoice(back[channel], random.x);
        const float stretch = medium.stretch[channel];
        const float along = stretch - (stretch + 1.0) * exp(-random.x * log((stretch + 1.0) / (stretch - 1.0)));
        const float cosine = clamp(backwards ? -along : along, -1.0, 1.0);
        const float angle = TwoPi * random.y;
        const float sine = sqrt(saturate(1.0 - cosine * cosine));
        turn.direction = PathWalkDirectionAround(slabNormal, float3(sine * cos(angle), sine * sin(angle), cosine));
    } else {
        turn.direction = PathWalkDirectionAround(direction, HenyeyGreensteinDirection(random, medium.phaseG));
    }

    const float phase = HenyeyGreensteinPhase(medium.phaseG, -dot(direction, turn.direction));
    const float guided = PathWalkGuidedPdf(medium, channels, back, dot(turn.direction, slabNormal));
    turn.weight = phase / lerp(phase, guided, medium.guided);
    return turn;
}

float4 PathWalkRandom(uint seed, uint number) {
    const uint4 bits = HashPcg4D(uint4(seed, number, 0u, 0u));
    return float4(UintToUnitFloat(bits.xy), UintToUnitFloat(bits.zw));
}

// 들어온 자리에서 매질을 떠날 때까지 걷는다. maxSteps를 넘으면 found가 거짓이다. entryRandom은 들어가는 방향, seed는 걸음의
// 난수다.
PathWalkExit WalkPathMedium(PathWalkMedium medium, PathWalkEntry entry, float3 weight, float2 entryRandom, uint seed,
                            uint maxSteps) {
    PathWalkExit left = (PathWalkExit)0;
    PathWalkSlab slab;
    slab.origin = entry.position;
    slab.normal = entry.normal;
    slab.thickness = 0.0;
    float3 position = entry.position;
    // 면을 떠나는 광선만 시작을 안쪽으로 띄운다. 걸은 자리(position)는 띄우지 않은 점에서 잰다.
    float3 inset = entry.inset;
    float3 direction = PathWalkDirectionAround(-entry.normal, CosineHemisphere(entryRandom));
    int interfaces = entry.frontFace ? 1 : -1;
    bool measures = medium.guided > 0.0;
    const float reach =
        PathWalkThicknessPaths / min(medium.extinction.x, min(medium.extinction.y, medium.extinction.z));
    [loop]
    for (uint number = 0u; number < maxSteps && !left.found; ++number) {
        const float3 energy = weight * medium.albedo;
        const float total = energy.x + energy.y + energy.z;
        if (!(total > 0.0)) {
            break;
        }

        [branch]
        if (measures) {
            int crossed = interfaces;
            const PathWalkHit behind = TracePathWalk(position + inset, -slab.normal, reach, crossed);
            slab.thickness = behind.found ? behind.distanceAlong : 0.0;
            measures = false;
        }

        const float3 channels = energy / total;
        const float3 back = PathWalkBackShare(medium, slab, position);
        const float cosine = dot(direction, slab.normal);
        const float4 random = PathWalkRandom(seed, number);
        const float distanceAlong = SamplePathWalkDistance(medium, channels, cosine, back, random.x);
        const PathWalkHit hit = TracePathWalk(position + inset, direction, distanceAlong, interfaces);
        const float travelled = hit.found ? hit.distanceAlong : distanceAlong;
        weight *= PathWalkTravel(medium, channels, cosine, back, travelled, !hit.found);
        position += direction * travelled;
        if (hit.found) {
            // 면 위의 점은 광선이 실제로 닿은 자리다.
            position += inset;
            // 광선이 가던 쪽이 바깥이다.
            const float3 outward = dot(hit.normal, direction) < 0.0 ? -hit.normal : hit.normal;
            if (random.y < FresnelDielectric(PathWalkEta, saturate(dot(outward, direction)))) {
                direction = ReflectDirection(direction, outward);
                inset = -outward * PathWalkBiasAt(position, travelled);
                slab.origin = position;
                slab.normal = outward;
                measures = medium.guided > 0.0;
                interfaces = hit.frontFace ? -1 : 1;
            } else {
                left.found = true;
                left.position = position;
                left.normal = outward;
                left.weight = weight;
                left.hit = hit;
            }
        } else {
            const PathWalkTurn turn = SamplePathWalkTurn(medium, channels, back, slab.normal, direction, random.zw);
            direction = turn.direction;
            weight *= turn.weight;
            inset = float3(0.0, 0.0, 0.0);
        }
    }

    return left;
}
