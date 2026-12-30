// VoxelConeTracing 모드 0 cone 추적이다(Docs/Design/Renderer 36.4a절 VC3 — CPU 짝 Renderer/VoxelConeTracing.cpp
// SampleVoxelOpacity·TraceVoxelCone·TraceVoxelAmbientOcclusion과 같은 규칙). 자원은 include하는 쪽이 둔다:
// voxelBrickAtlasRead(RGBA8 3D — r = opacity), voxelPageTable(R32Uint 3D — P × P × (P × 단계)), voxelLevels(단계마다
// float4 둘 — (창 최소 translated world, voxel 크기), (창 원점 mod P, 페이지 크기)), 단계 수 등은 아래 매크로.
#pragma once

// 상수는 include하는 쪽이 매크로로 준다(그 pass의 루트 상수 멤버 — GLES 상수 버퍼 emulation이 멤버 경로를 찾는다):
// VOXEL_TRACE_LEVELS·PAGES·POOL(단계 수·페이지 수·pool 한 변), VOXEL_TRACE_MIN_VOXEL·CONE_MAX·FALLOFF(최소 voxel·원뿔 길이·
// 거리 감쇠 — cone 추적만).
#if !defined(VOXEL_TRACE_LEVELS) || !defined(VOXEL_TRACE_PAGES) || !defined(VOXEL_TRACE_POOL) || !defined(VOXEL_TRACE_MIN_VOXEL)
#error "VoxelConeTrace.rsh needs VOXEL_TRACE_LEVELS, VOXEL_TRACE_PAGES, VOXEL_TRACE_POOL and VOXEL_TRACE_MIN_VOXEL"
#endif

// brick 한 변·brick 없음 표지·cone 상수(Renderer/VoxelConeTracing.h VoxelBrickSize·VoxelNoBrick·VoxelCone*)다.
static const uint VoxelTraceBrickSize = 16u;
static const uint VoxelTraceNoBrick = 0xFFFFFFFFu;
// 정적·동적 층 페이지 표 칸(36.6c절 BW5c — CPU VoxelPageTableEntry): 하위 16비트 정적 brick(0xFFFF 없음), 상위 16비트
// 동적 brick + 1(0 없음)이다. 두 자리 모두 0xFFFE는 아직 만들지 않음이다(36.7.3절 VC8c).
static const uint VoxelTraceLayerNoBrick = 0xFFFFu;
static const uint VoxelTraceLayerUnbuilt = 0xFFFEu;
static const uint VoxelTraceLayerShift = 16u;

uint VoxelTraceStaticBrick(uint entry) {
    const uint low = entry & VoxelTraceLayerNoBrick;
    return low == VoxelTraceLayerNoBrick || low == VoxelTraceLayerUnbuilt ? VoxelTraceNoBrick : low;
}

uint VoxelTraceDynamicBrick(uint entry) {
    const uint high = entry >> VoxelTraceLayerShift;
    return entry == VoxelTraceNoBrick || high == 0u || high == VoxelTraceLayerUnbuilt ? VoxelTraceNoBrick : high - 1u;
}

// 칸의 어느 층이든 아직 만들지 않았는가다.
bool VoxelTraceUnbuilt(uint entry) {
    return entry != VoxelTraceNoBrick && ((entry & VoxelTraceLayerNoBrick) == VoxelTraceLayerUnbuilt ||
                                          (entry >> VoxelTraceLayerShift) == VoxelTraceLayerUnbuilt);
}

static const uint VoxelTraceConeCount = 6u;
static const float VoxelTraceHalfAngleTan = 0.57735026918962576;
static const float VoxelTraceRingCos = 0.5;
static const float VoxelTraceRingSin = 0.86602540378443865;
static const float VoxelTraceOpaqueAlpha = 0.99;
static const uint VoxelTraceMaxSteps = 64u;
// cone이 적어도 걷는 거리(시작 voxel의 배수 — CPU VoxelConeMinReachVoxels)다.
static const float VoxelTraceMinReachVoxels = 4.0;
// 고리 다섯의 방위 cos·sin(2πk/5)이다.
static const float VoxelTraceRingAzimuthCos[5] = {1.0, 0.30901699437494742, -0.80901699437494742,
                                                  -0.80901699437494742, 0.30901699437494742};
static const float VoxelTraceRingAzimuthSin[5] = {0.0, 0.95105651629515357, 0.58778525229247313,
                                                  -0.58778525229247313, -0.95105651629515357};

struct VoxelTraceLevel {
    float3 windowMin;
    float voxelSize;
    uint3 originMod;
    float pageSize;
};

VoxelTraceLevel VoxelTraceLoadLevel(uint level) {
    const float4 first = voxelLevels.Load(int(level * 2u));
    const float4 second = voxelLevels.Load(int(level * 2u + 1u));
    VoxelTraceLevel result;
    result.windowMin = first.xyz;
    result.voxelSize = first.w;
    result.originMod = uint3(second.xyz);
    result.pageSize = second.w;
    return result;
}

// 단계 level의 opacity trilinear다(꼭짓점마다 페이지 표 → brick → atlas). 반 voxel 줄인 창 밖이면 −1이다. 읽는
// 페이지 가운데 아직 만들지 않은 것이 있어도 −1이라 부르는 쪽이 한 단계 넓은 표본을 쓴다(가장 넓은 단계에서는 비어 있는 것으로 본다).
// VOXEL_TRACE_RADIANCE면 같은 꼭짓점의 radiance(voxelRadianceRead) 가중 합을 color에 둔다(36.4b절 VC4c).
float VoxelTraceOpacityColor(uint level, float3 position, out float3 color) {
    color = float3(0.0, 0.0, 0.0);
    const VoxelTraceLevel info = VoxelTraceLoadLevel(level);
    const uint pages = VOXEL_TRACE_PAGES;
    const float extent = float(pages * VoxelTraceBrickSize) - 1.0;
    const float3 v = (position - info.windowMin) / info.voxelSize - 0.5;
    if (!(v.x >= 0.0 && v.y >= 0.0 && v.z >= 0.0 && v.x <= extent && v.y <= extent && v.z <= extent)) {
        return -1.0;
    }

    const float3 baseFloor = floor(v);
    const uint3 base = uint3(baseFloor);
    const float3 fraction = v - baseFloor;
    // 같은 brick 안에서는 하드웨어가 세 축을 보간한다. 이웃 brick은 atlas에서 떨어져
    // 있으므로 경계를 넘는 축만 양쪽 texel 중심에서 따로 읽어 합친다.
    const uint3 local = base % VoxelTraceBrickSize;
    const bool3 edge = local == VoxelTraceBrickSize - 1u;
    const float3 split = float3(edge) * fraction;
    const float3 offset = (fraction - split) + 0.5;
    const uint mask = (split.x > 0.0 ? 1u : 0u) | (split.y > 0.0 ? 2u : 0u) | (split.z > 0.0 ? 4u : 0u);
    // 한 변의 brick 수는 2의 거듭제곱이다(설정 검사가 pool 128·256만 받는다 — 43.5a절 BW1). brick 좌표는 축마다
    // log2(brick 수) bit다.
    const uint axisBits = firstbithigh(VOXEL_TRACE_POOL / VoxelTraceBrickSize);
    const uint axisMask = (1u << axisBits) - 1u;
    float result = 0.0;
    bool layered = false;
    bool unbuilt = false;
    // mask의 부분집합만 순회한다. 경계가 없으면 표 조회와 필터링은 한 번이다.
    [loop] for (uint corner = mask; ; corner = (corner - 1u) & mask) {
        const uint3 bits = uint3(corner & 1u, (corner >> 1) & 1u, (corner >> 2) & 1u);
        const uint3 c = base + bits;
        const float wx = bits.x != 0u ? split.x : 1.0 - split.x;
        const float wy = bits.y != 0u ? split.y : 1.0 - split.y;
        const float wz = bits.z != 0u ? split.z : 1.0 - split.z;
        const float weight = wx * wy * wz;
        if (weight > 0.0) {
            // 두 항이 모두 [0, pages)라 한 번만 감으면 된다. pages는 2의 거듭제곱이 아닐 수도 있다.
            const uint3 page = info.originMod + c / VoxelTraceBrickSize;
            const uint3 slot = min(page, page - pages);
            // 두 층(정적·동적 — 36.6c절 BW5c)을 더한다.
            const uint entry = voxelPageTable.Load(int4(slot.x, slot.y, slot.z + level * pages, 0));
            unbuilt = unbuilt || VoxelTraceUnbuilt(entry);
            [unroll] for (uint layer = 0u; layer < 2u; ++layer) {
                const uint brick = layer == 0u ? VoxelTraceStaticBrick(entry) : VoxelTraceDynamicBrick(entry);
                if (brick != VoxelTraceNoBrick) {
                    layered = layered || layer == 1u;
                    const uint3 brickOrigin =
                        uint3(brick & axisMask, (brick >> axisBits) & axisMask, brick >> (2u * axisBits)) *
                        VoxelTraceBrickSize;
                    const float3 uvw = (float3(brickOrigin + c % VoxelTraceBrickSize) + offset) / float(VOXEL_TRACE_POOL);
                    result += weight * voxelBrickAtlasRead.SampleLevel(voxelBrickAtlasReadSampler, uvw, 0).r;
#if VOXEL_TRACE_RADIANCE
                    color += weight * voxelRadianceRead.SampleLevel(voxelRadianceReadSampler, uvw, 0).rgb;
#endif
                }
            }
        }

        if (corner == 0u) {
            break;
        }
    }

    // 동적 층을 읽은 표본만 합이 1을 넘으면 정규화한다(CPU SampleVoxelOpacityColor와 같다).
    if (layered && result > 1.0) {
#if VOXEL_TRACE_RADIANCE
        color *= 1.0 / result;
#endif
        result = 1.0;
    }

    return unbuilt && level + 1u < VOXEL_TRACE_LEVELS ? -1.0 : result;
}

#ifndef VOXEL_TRACE_DIRECTIONAL
#define VOXEL_TRACE_DIRECTIONAL 0
#endif

#if VOXEL_TRACE_DIRECTIONAL
// 6방향 표본이다(36.6d절 BW5d — CPU SampleVoxelDirectionalColor와 같은 규칙). 단계 level(≥ 1)의 축소 영역(단계 level − 1 창
// 최소부터 축마다 S = 8P voxel)에서 연속 voxel 좌표가 [0, S − 1]이면 진행 방향 부호 쪽 면 셋의 삼선형 값을 |성분| ÷ Σ|성분|로
// 섞는다. 영역 밖이면 −1이다. 방향 텍스처는 단계 홀짝 둘(voxelDirectionalOdd — 단계 1·3·5·7, voxelDirectionalEven — 2·4·6)이고
// slab은 (단계 slab × 6 + 면) × S다.
static const uint VoxelTraceDirectionalFaces = 6u;
static const uint VoxelTraceDirectionalVoxelsPerPage = 8u;

float VoxelTraceDirectionalColor(uint level, float3 position, float3 direction, out float3 color) {
    color = float3(0.0, 0.0, 0.0);
    if (level == 0u) {
        return -1.0;
    }

    const uint size = VOXEL_TRACE_PAGES * VoxelTraceDirectionalVoxelsPerPage;
    const VoxelTraceLevel finer = VoxelTraceLoadLevel(level - 1u);
    const float voxel = VoxelTraceLoadLevel(level).voxelSize;
    const float3 u = (position - finer.windowMin) / voxel - 0.5;
    if (any(u < 0.0) || any(u > float(size - 1u))) {
        return -1.0;
    }

    const float3 magnitude = abs(direction);
    const float total = magnitude.x + magnitude.y + magnitude.z;
    if (!(total > 0.0)) {
        return -1.0;
    }

    const uint levels = VOXEL_TRACE_LEVELS;
    const bool odd = (level & 1u) != 0u;
    const uint slab = odd ? (level - 1u) / 2u : level / 2u - 1u;
    const uint slabs = odd ? max(1u, levels / 2u) : max(1u, (levels - 1u) / 2u);
    const float3 dims = float3(float(size), float(size), float(size * VoxelTraceDirectionalFaces * slabs));
    float opacity = 0.0;
    [unroll] for (uint axis = 0u; axis < 3u; ++axis) {
        const float share = magnitude[axis] / total;
        if (share > 0.0) {
            const uint face = axis * 2u + (direction[axis] >= 0.0 ? 0u : 1u);
            const float zBase = float((slab * VoxelTraceDirectionalFaces + face) * size);
            const float3 uvw = (float3(u.x, u.y, zBase + u.z) + 0.5) / dims;
            const float4 value = odd ? voxelDirectionalOdd.SampleLevel(voxelDirectionalOddSampler, uvw, 0)
                                     : voxelDirectionalEven.SampleLevel(voxelDirectionalEvenSampler, uvw, 0);
            color += share * value.rgb;
            opacity += share * value.a;
        }
    }

    return opacity;
}
#endif

float VoxelTraceOpacity(uint level, float3 position) {
    float3 color;
    return VoxelTraceOpacityColor(level, position, color);
}

// 표면에서 cone을 시작할 voxel 크기다(36.7.4절 — CPU VoxelSurfaceVoxelSize와 같은 규칙). 단계 minLevel부터 위치가 창
// 가장자리에서 네 voxel 넘게 안쪽이고 그 페이지가 만들어진 첫 단계의 voxel 크기다. 없으면 가장 넓은 단계다.
static const float VoxelTraceSurfaceMargin = 4.0;

float VoxelTraceSurfaceVoxel(float3 position, uint minLevel) {
    const uint pages = VOXEL_TRACE_PAGES;
    const float extent = float(pages * VoxelTraceBrickSize) - VoxelTraceSurfaceMargin;
    [loop] for (uint level = minLevel; level < VOXEL_TRACE_LEVELS; ++level) {
        const VoxelTraceLevel info = VoxelTraceLoadLevel(level);
        const float3 v = (position - info.windowMin) / info.voxelSize;
        if (all(v >= VoxelTraceSurfaceMargin) && all(v <= extent)) {
            const uint3 page = info.originMod + uint3(v) / VoxelTraceBrickSize;
            const uint3 slot = min(page, page - pages);
            if (!VoxelTraceUnbuilt(voxelPageTable.Load(int4(slot.x, slot.y, slot.z + level * pages, 0)))) {
                return info.voxelSize;
            }
        }
    }

    return VoxelTraceLoadLevel(VOXEL_TRACE_LEVELS - 1u).voxelSize;
}

// cone 하나의 가림(0–1)이다. origin은 법선 쪽으로 startVoxel 하나 옮긴 시작점이고, startVoxel은 첫 걸음 거리와 가장 작은
// 지름이다(표면이면 VoxelTraceSurfaceVoxel). light는 radiance 누적(L += (1 − a)·α'·C/α — VOXEL_TRACE_RADIANCE일 때,
// 36.4b절 VC4c)이다. toWindowEnd면 VOXEL_TRACE_CONE_MAX에서 멈추지 않고 가장 넓은 단계의 창 끝까지 걷는다(반사 — 36.7.4절).
float VoxelTraceConeApertureLight(float3 origin, float3 direction, float halfAngleTan, float startVoxel, bool toWindowEnd,
                                  out float3 light, out float coneAlpha) {
    light = float3(0.0, 0.0, 0.0);
    coneAlpha = 0.0;
    const uint levels = VOXEL_TRACE_LEVELS;
    const float v0 = VOXEL_TRACE_MIN_VOXEL;
    // 표면 voxel이 커도 몇 걸음은 걷는다(36.7.4절).
    const float coneMaxLength = max(VOXEL_TRACE_CONE_MAX, startVoxel * VoxelTraceMinReachVoxels);
    const float falloff = VOXEL_TRACE_FALLOFF;
    float t = startVoxel;
    float alpha = 0.0;
    float occlusion = 0.0;
    [loop] for (uint step = 0u; step < VoxelTraceMaxSteps; ++step) {
        if (!toWindowEnd && t > coneMaxLength) {
            break;
        }

        const float diameter = max(startVoxel, 2.0 * t * halfAngleTan);
        uint level = min(uint(max(0.0, floor(log2(diameter / v0)))), levels - 1u);
        const float3 position = origin + direction * t;
        float sampled = -1.0;
        float3 color = float3(0.0, 0.0, 0.0);
        [loop] for (; level < levels; ++level) {
#if VOXEL_TRACE_DIRECTIONAL
            // 위 단계의 축소 영역은 방향 값(36.6d절 BW5d), 그 밖은 무방향 표본이다. HLSL ?:는 양쪽을 다
            // 계산하므로 if로 끔일 때 방향 표본을 읽지 않는다.
            sampled = -1.0;
            if (VOXEL_TRACE_DIRECTIONAL_ON && level >= 1u) {
                sampled = VoxelTraceDirectionalColor(level, position, direction, color);
            }

            if (sampled < 0.0) {
                sampled = VoxelTraceOpacityColor(level, position, color);
            }
#else
            sampled = VoxelTraceOpacityColor(level, position, color);
#endif
            if (sampled >= 0.0) {
                break;
            }
        }

        if (sampled < 0.0) {
            break;
        }

        const float stride = diameter * 0.5;
        const float corrected = 1.0 - pow(1.0 - min(sampled, 1.0), stride / VoxelTraceLoadLevel(level).voxelSize);
        occlusion += (1.0 - alpha) * corrected / (1.0 + falloff * t);
        if (sampled > 0.0) {
            light += (1.0 - alpha) * corrected * (color / sampled);
        }

        alpha += (1.0 - alpha) * corrected;
        if (alpha >= VoxelTraceOpaqueAlpha) {
            break;
        }

        t += stride;
    }

    coneAlpha = alpha;
    return min(occlusion, 1.0);
}

float VoxelTraceConeLight(float3 origin, float3 direction, float startVoxel, out float3 light) {
    float coneAlpha;
    return VoxelTraceConeApertureLight(origin, direction, VoxelTraceHalfAngleTan, startVoxel, false, light, coneAlpha);
}

// 반사 cone 반각 tan이다(36.4d절 VC6 — CE lobe 지수 n = 2^(10 × (1 − roughness) + 1)의 반값 각 acos(0.5^(1/n))).
float VoxelSpecularHalfAngleTan(float roughness) {
    const float exponent = exp2(10.0 * (1.0 - saturate(roughness)) + 1.0);
    return tan(acos(pow(0.5, 1.0 / exponent)));
}

// 표면의 voxel 가시도 V(0 가림 – 1 열림)와 확산 irradiance ÷ π(cosine 가중 평균 radiance, 받는 쪽은 diffuse color만
// 곱한다 — 36.9절, VOXEL_TRACE_RADIANCE)다. normal은
// 단위 벡터다(Duff 2017 branchless ONB 접선 기저). rotation은 고리 방위 회전(cos θ, sin θ — 36.4e절 VC7b, (1, 0)이면
// 그대로), startVoxel은 표면 voxel 크기(VoxelTraceSurfaceVoxel)다.
float VoxelTraceAmbientOcclusionLight(float3 position, float3 normal, float2 rotation, float startVoxel,
                                      out float3 irradiance) {
    const float sign = normal.z >= 0.0 ? 1.0 : -1.0;
    const float a = -1.0 / (sign + normal.z);
    const float b = normal.x * normal.y * a;
    const float3 tangent = float3(1.0 + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
    const float3 bitangent = float3(b, sign + normal.y * normal.y * a, -normal.y);
    const float3 origin = position + normal * startVoxel;
    float3 light = float3(0.0, 0.0, 0.0);
    float occluded = VoxelTraceConeLight(origin, normal, startVoxel, light);
    float3 gathered = light;
    float total = 1.0;
    [unroll] for (uint ring = 0u; ring < VoxelTraceConeCount - 1u; ++ring) {
        const float c = VoxelTraceRingAzimuthCos[ring];
        const float s = VoxelTraceRingAzimuthSin[ring];
        const float3 around =
            tangent * (c * rotation.x - s * rotation.y) + bitangent * (s * rotation.x + c * rotation.y);
        const float3 direction = normal * VoxelTraceRingCos + around * VoxelTraceRingSin;
        occluded += VoxelTraceRingCos * VoxelTraceConeLight(origin, direction, startVoxel, light);
        gathered += VoxelTraceRingCos * light;
        total += VoxelTraceRingCos;
    }

    irradiance = gathered / total;
    return 1.0 - occluded / total;
}

// 반투명 볼륨 셀의 확산 irradiance ÷ π다(36.4e·36.9절 — CPU TraceVoxelTranslucencyIrradiance): 축 cone 여섯(+X, −X, +Y,
// −Y, +Z, −Z — 원점 이동 없음)의 radiance 평균이다.
float3 VoxelTraceTranslucencyIrradiance(float3 position) {
    float3 gathered = float3(0.0, 0.0, 0.0);
    [unroll] for (uint axis = 0u; axis < VoxelTraceConeCount; ++axis) {
        const float sign = (axis & 1u) != 0u ? -1.0 : 1.0;
        const uint component = axis >> 1;
        const float3 direction =
            float3(component == 0u ? sign : 0.0, component == 1u ? sign : 0.0, component == 2u ? sign : 0.0);
        float3 light = float3(0.0, 0.0, 0.0);
        VoxelTraceConeLight(position, direction, VOXEL_TRACE_MIN_VOXEL, light);
        gathered += light;
    }

    return gathered / float(VoxelTraceConeCount);
}

// voxel 광선 가시성이다(36.4b절 VC4b — CPU VoxelLightVisibility와 같은 규칙): position(voxel 중심)에서 방향 direction(광원
// 쪽 단위 벡터)으로 1 voxel부터(축 방향은 voxel 중심을 표본 — 한 겹 가림도 막힌다) voxel 하나씩 opacity를 누적한다. 그 단계 창을
// 벗어나면 더 넓은 단계에서 같은 점부터 그 단계 voxel 크기로 이어 걷는다(36.6a절 BW5a). distance를 넘거나 가장 넓은 단계의 창
// 밖이거나 불투명(0.99)이면 끝난다(64 걸음 상한). coarsen이면 16 걸음마다 한 단계 넓혀 창 끝까지 걷는다(directional — 36.7.5절, 걸음 상한은 창 끝에 닿는 수다).
// 1 − 누적 α다.
static const float VoxelVisibilityStartVoxels = 1.0;
static const uint VoxelVisibilityCoarsenSteps = 16u;
// local 광원의 광선이 광원보다 먼저 끝나는 거리(voxel 배수 — CPU VoxelVisibilityLightClearVoxels, 36.9절)다. 등기구가 광원이
// 든 voxel을 채워도 자기 빛을 막지 않는다.
static const float VoxelVisibilityLightClearVoxels = 1.5;

float VoxelLightVisibility(uint level, float3 position, float3 direction, float distance, bool coarsen) {
    float voxel = VoxelTraceLoadLevel(level).voxelSize;
    float t = VoxelVisibilityStartVoxels * voxel;
    float alpha = 0.0;
    const uint maxSteps = coarsen ? VoxelVisibilityCoarsenSteps * (VOXEL_TRACE_LEVELS - 1u) +
                                        VOXEL_TRACE_PAGES * VoxelTraceBrickSize
                                  : VoxelTraceMaxSteps;
    [loop] for (uint step = 0u; step < maxSteps; ++step) {
        if (t + (coarsen ? 0.0 : VoxelVisibilityLightClearVoxels * voxel) > distance) {
            break;
        }

        if (coarsen && step > 0u && step % VoxelVisibilityCoarsenSteps == 0u && level + 1u < VOXEL_TRACE_LEVELS) {
            ++level;
            voxel = VoxelTraceLoadLevel(level).voxelSize;
        }

        const float3 samplePosition = position + direction * t;
        float sampled = VoxelTraceOpacity(level, samplePosition);
        [loop] while (sampled < 0.0 && level + 1u < VOXEL_TRACE_LEVELS) {
            ++level;
            voxel = VoxelTraceLoadLevel(level).voxelSize;
            sampled = VoxelTraceOpacity(level, samplePosition);
        }

        if (sampled < 0.0) {
            break;
        }

        alpha += (1.0 - alpha) * min(sampled, 1.0);
        if (alpha >= VoxelTraceOpaqueAlpha) {
            break;
        }

        t += voxel;
    }

    return 1.0 - alpha;
}
