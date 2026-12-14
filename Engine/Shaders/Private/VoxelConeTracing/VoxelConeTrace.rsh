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
static const uint VoxelTraceConeCount = 6u;
static const float VoxelTraceHalfAngleTan = 0.57735026918962576;
static const float VoxelTraceRingCos = 0.5;
static const float VoxelTraceRingSin = 0.86602540378443865;
static const float VoxelTraceOpaqueAlpha = 0.99;
static const uint VoxelTraceMaxSteps = 64u;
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

// 단계 level의 opacity trilinear다(꼭짓점마다 페이지 표 → brick → atlas). 반 voxel 줄인 창 밖이면 −1이다.
// VOXEL_TRACE_RADIANCE면 같은 꼭짓점의 radiance(voxelRadianceRead) 가중 합을 color에 둔다(36.4b절 VC4c).
float VoxelTraceOpacityColor(uint level, float3 position, float3 direction, bool lighting, out float3 color, out float voxelSize) {
    color = float3(0.0, 0.0, 0.0);
    const VoxelTraceLevel info = VoxelTraceLoadLevel(level);
    voxelSize = info.voxelSize;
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
    // pool 한 변은 128 또는 256 texel이므로 brick 좌표는 축마다 3 또는 4 bit다.
    const uint axisBits = VOXEL_TRACE_POOL == 128u ? 3u : 4u;
    const uint axisMask = (1u << axisBits) - 1u;
    float result = 0.0;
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
            const uint entry = voxelPageTable.Load(int4(slot.x, slot.y, slot.z + level * pages, 0));
            if (entry != VoxelTraceNoBrick) {
                const uint brick = entry & 0xffffu;
                const uint3 brickOrigin =
                    uint3(brick & axisMask, (brick >> axisBits) & axisMask, brick >> (2u * axisBits)) *
                    VoxelTraceBrickSize;
                const float3 uvw = (float3(brickOrigin + c % VoxelTraceBrickSize) + offset) / float(VOXEL_TRACE_POOL);
                if (VOXEL_DIRECTIONAL && lighting && VOXEL_HAS_RADIANCE) {
                    // 광선이 향하는 쪽의 반대 면을 읽는다. alpha와 미리 곱한 RGB에 같은 가중치를 적용한다.
                    const float3 d = abs(direction);
                    const float face = d.x >= max(d.y, d.z) ? (direction.x < 0.0 ? 0.0 : 1.0) :
                                       d.y >= d.z ? (direction.y < 0.0 ? 2.0 : 3.0) :
                                                    (direction.z < 0.0 ? 4.0 : 5.0);
                    const float3 address = float3(uvw.xy, (uvw.z * 2.0 + face) / 6.0);
                    const float4 light = voxelRadianceRead.SampleLevel(voxelRadianceReadSampler, address, 0);
                    result += weight * light.a;
                    color += weight * light.rgb;
                } else {
                    float opacity = 0.0;
                    if (!VOXEL_DIRECTIONAL || (entry & 0x10000u) != 0u) {
                        opacity = voxelBrickAtlasRead.SampleLevel(voxelBrickAtlasReadSampler, uvw, 0).r;
                    }

                    if (VOXEL_DIRECTIONAL && (entry & 0x20000u) != 0u) {
                        opacity = max(opacity, voxelBrickAtlasRead.SampleLevel(voxelBrickAtlasReadSampler,
                            uvw + float3(0.0, 0.0, 0.5), 0).r);
                    }

                    result += weight * opacity;
#if VOXEL_TRACE_RADIANCE
                    if (lighting && VOXEL_HAS_RADIANCE) {
                        color += weight * voxelRadianceRead.SampleLevel(voxelRadianceReadSampler, uvw, 0).rgb;
                    }
#endif
                }
            }
        }

        if (corner == 0u) {
            break;
        }
    }

    return result;
}

float VoxelTraceOpacity(uint level, float3 position) {
    float3 color;
    float voxelSize;
    return VoxelTraceOpacityColor(level, position, float3(0.0, 0.0, 0.0), false, color, voxelSize);
}

// cone 하나의 가림(0–1)이다. origin은 법선 쪽으로 최소 voxel 하나 옮긴 시작점이다. light는 radiance 누적(L += (1 − a)·
// α'·C/α — VOXEL_TRACE_RADIANCE일 때, 36.4b절 VC4c)이다.
float VoxelTraceConeApertureLight(float3 origin, float3 direction, float halfAngleTan, out float3 light,
                                  out float coneAlpha) {
    light = float3(0.0, 0.0, 0.0);
    coneAlpha = 0.0;
    const uint levels = VOXEL_TRACE_LEVELS;
    const float v0 = VOXEL_TRACE_MIN_VOXEL;
    const float coneMaxLength = VOXEL_TRACE_CONE_MAX;
    const float falloff = VOXEL_TRACE_FALLOFF;
    float t = v0;
    float alpha = 0.0;
    float occlusion = 0.0;
    [loop] for (uint step = 0u; step < VoxelTraceMaxSteps; ++step) {
        if (t > coneMaxLength) {
            break;
        }

        const float diameter = max(v0, 2.0 * t * halfAngleTan);
        uint level = min(uint(max(0.0, floor(log2(diameter / v0)))), levels - 1u);
        const float3 position = origin + direction * t;
        float sampled = -1.0;
        float3 color = float3(0.0, 0.0, 0.0);
        float voxelSize = v0;
        [loop] for (; level < levels; ++level) {
            sampled = VoxelTraceOpacityColor(level, position, direction, true, color, voxelSize);
            if (sampled >= 0.0) {
                break;
            }
        }

        if (sampled < 0.0) {
            break;
        }

        const float stride = diameter * 0.5;
        // 빈 셀은 보정 불투명도가 0이다. 유효한 단계에서 이미 읽은 크기를 그대로 사용한다.
        if (sampled > 0.0) {
            const float corrected = 1.0 - pow(1.0 - min(sampled, 1.0), stride / voxelSize);
            const float contribution = (1.0 - alpha) * corrected;
            occlusion += contribution / (1.0 + falloff * t);
            light += contribution * (color / sampled);
            alpha += contribution;
            if (alpha >= VoxelTraceOpaqueAlpha) {
                break;
            }
        }

        t += stride;
    }

    coneAlpha = alpha;
    return min(occlusion, 1.0);
}

float VoxelTraceConeLight(float3 origin, float3 direction, out float3 light) {
    float coneAlpha;
    return VoxelTraceConeApertureLight(origin, direction, VoxelTraceHalfAngleTan, light, coneAlpha);
}

// 반사 cone 반각 tan이다(36.4d절 VC6 — CE lobe 지수 n = 2^(10 × (1 − roughness) + 1)의 반값 각 acos(0.5^(1/n))).
float VoxelSpecularHalfAngleTan(float roughness) {
    const float exponent = exp2(10.0 * (1.0 - saturate(roughness)) + 1.0);
    return tan(acos(pow(0.5, 1.0 / exponent)));
}

float VoxelTraceCone(float3 origin, float3 direction) {
    float3 light;
    return VoxelTraceConeLight(origin, direction, light);
}

// 표면의 voxel 가시도 V(0 가림 – 1 열림)와 확산 irradiance(π × 가중 평균 radiance — VOXEL_TRACE_RADIANCE)다. normal은
// 단위 벡터다(Duff 2017 branchless ONB 접선 기저). rotation은 고리 방위 회전(cos θ, sin θ — 36.4e절 VC7b, (1, 0)이면 그대로)이다.
float VoxelTraceAmbientOcclusionLightRotated(float3 position, float3 normal, float2 rotation, out float3 irradiance) {
    const float sign = normal.z >= 0.0 ? 1.0 : -1.0;
    const float a = -1.0 / (sign + normal.z);
    const float b = normal.x * normal.y * a;
    const float3 tangent = float3(1.0 + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
    const float3 bitangent = float3(b, sign + normal.y * normal.y * a, -normal.y);
    const float3 origin = position + normal * VOXEL_TRACE_MIN_VOXEL;
    float3 light = float3(0.0, 0.0, 0.0);
    float occluded = VoxelTraceConeLight(origin, normal, light);
    float3 gathered = light;
    float total = 1.0;
    [unroll] for (uint ring = 0u; ring < VoxelTraceConeCount - 1u; ++ring) {
        const float c = VoxelTraceRingAzimuthCos[ring];
        const float s = VoxelTraceRingAzimuthSin[ring];
        const float3 around =
            tangent * (c * rotation.x - s * rotation.y) + bitangent * (s * rotation.x + c * rotation.y);
        const float3 direction = normal * VoxelTraceRingCos + around * VoxelTraceRingSin;
        occluded += VoxelTraceRingCos * VoxelTraceConeLight(origin, direction, light);
        gathered += VoxelTraceRingCos * light;
        total += VoxelTraceRingCos;
    }

    irradiance = gathered * (Pi / total);
    return 1.0 - occluded / total;
}

float VoxelTraceAmbientOcclusionLight(float3 position, float3 normal, out float3 irradiance) {
    return VoxelTraceAmbientOcclusionLightRotated(position, normal, float2(1.0, 0.0), irradiance);
}

float VoxelTraceAmbientOcclusionRotated(float3 position, float3 normal, float2 rotation) {
    float3 irradiance;
    return VoxelTraceAmbientOcclusionLightRotated(position, normal, rotation, irradiance);
}

float VoxelTraceAmbientOcclusion(float3 position, float3 normal) {
    return VoxelTraceAmbientOcclusionRotated(position, normal, float2(1.0, 0.0));
}

// 반투명 볼륨 셀의 확산 irradiance다(36.4e절 VC7a — CPU TraceVoxelTranslucencyIrradiance): 축 cone 여섯(+X, −X, +Y,
// −Y, +Z, −Z — 원점 이동 없음)의 radiance 합 × π / 6이다.
float3 VoxelTraceTranslucencyIrradiance(float3 position) {
    float3 gathered = float3(0.0, 0.0, 0.0);
    [unroll] for (uint axis = 0u; axis < VoxelTraceConeCount; ++axis) {
        const float sign = (axis & 1u) != 0u ? -1.0 : 1.0;
        const uint component = axis >> 1;
        const float3 direction =
            float3(component == 0u ? sign : 0.0, component == 1u ? sign : 0.0, component == 2u ? sign : 0.0);
        float3 light = float3(0.0, 0.0, 0.0);
        VoxelTraceConeLight(position, direction, light);
        gathered += light;
    }

    return gathered * (Pi / float(VoxelTraceConeCount));
}

// voxel 광선 가시성이다(36.4b절 VC4b — CPU VoxelLightVisibility와 같은 규칙): position(voxel 중심)에서 방향 direction(광원
// 쪽 단위 벡터)으로 한 voxel씩 전진한다. 창을 벗어나면 더 넓은 단계에서 같은 위치부터 가림을 이어 본다.
static const float VoxelVisibilityStartVoxels = 1.0;

float VoxelLightVisibility(uint level, float3 position, float3 direction, float distance) {
    float voxel = VoxelTraceLoadLevel(level).voxelSize;
    float t = VoxelVisibilityStartVoxels * voxel;
    float alpha = 0.0;
    [loop] for (uint step = 0u; step < VoxelTraceMaxSteps; ++step) {
        if (t > distance) {
            break;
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
