// 대기 광원의 불투명 그림자 한 점이다(Docs/Design/Renderer 44.5d절 VC4b2·53.6절 — UE ComputeLight0VolumeShadowing,
// VolumeLightingCommonSampling.ush:121–147). 볼륨 구름 추적(구름 상수 cloudOpaqueShadow)과 대기 적분(CloudShadowSampling
// skyOpaqueShadow0·1)이 함께 쓴다. 포함하는 셰이더는 View 상수를 먼저 선언하고 광원 데이터 buffer를
// ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA, 그림자 atlas를 ATMOSPHERE_OPAQUE_SHADOW_ATLAS로 정의한다. 가상 그림자의 페이지 표와 풀은
// ATMOSPHERE_OPAQUE_SHADOW_PAGES·ATMOSPHERE_OPAQUE_SHADOW_POOL이다(Docs/Design/VirtualShadows 8.8절). 풀에 그리지 않는 형식은
// 읽지 않는다.
#ifndef ROCKS_ATMOSPHERE_OPAQUE_SHADOW_RSH
#define ROCKS_ATMOSPHERE_OPAQUE_SHADOW_RSH

// 그림자 view 데이터의 칸 번호다(Renderer/ShadowSetup.h ShadowViewFloat4Count 머리 주석 — 26.7절): 0–3 translated world →
// 타일 clip 행, 4 atlas uv 사상, 5 안쪽 영역, 6 (directional, near, 1/깊이 범위, 전이 배율 — 배치되지 않으면 w 0), 8
// (atlas 한 변, 역수, 수신자 bias 하한, 저장 깊이 bias)다.
#include "/Engine/Private/VirtualShadow/VirtualShadowFormat.rsh"
#if VIRTUAL_SHADOW_POOL_FORMAT
#include "/Engine/Private/Lighting/ForwardLightData.rsh"
#define VIRTUAL_SHADOW_MAPS ATMOSPHERE_OPAQUE_SHADOW_PAGES
#define VIRTUAL_SHADOW_POOL ATMOSPHERE_OPAQUE_SHADOW_POOL
#include "/Engine/Private/VirtualShadow/VirtualShadowSampling.rsh"
#endif

static const uint AtmosphereOpaqueShadowMappingRow = 4u;
static const uint AtmosphereOpaqueShadowBoundsRow = 5u;
static const uint AtmosphereOpaqueShadowParametersRow = 6u;
static const uint AtmosphereOpaqueShadowAtlasRow = 8u;

// source.x는 고른 cascade(배치된 가장 먼 단)의 그림자 view 데이터가 광원 데이터 안에서 시작하는 float4 위치, yz는 거리 fade의
// (배율, 오프셋), w는 켬이다. uv가 안쪽 영역 안이면 atlas 점 표본 d에 대해 clip.z + 저장 깊이 bias < d일 때 1, 아니면 0이고, 영역
// 밖·배치되지 않은 view는 1이다. 그 뒤 view 깊이 거리 fade f로 S = lerp(S, 1, f²)다. 끄면(w 0) 1이다. x가 음수면 가상 그림자의
// 첫 맵 번호를 담은 것(광원 데이터 칸 6의 y와 같은 부호화)이고 yz는 0이다. 그때 levelOffset과 mapOffset을 translated에 더해 단계를
// 고르고 투영한다(Docs/Design/VirtualShadows 8.4절). 지금 화면의 표를 읽으면 둘 다 0이다.
float AtmosphereOpaqueShadow(float4 source, float3 translated, float3 levelOffset, float3 mapOffset) {
    float shadow = 1.0;
#if VIRTUAL_SHADOW_POOL_FORMAT
    if (source.w > 0.0 && source.x < 0.0) {
        VirtualShadowQuery query = MakeVirtualShadowQuery(translated, float3(0.0, 0.0, 0.0), 0.0);
        query.coarse = true;
        query.levelOffset = levelOffset;
        query.mapOffset = mapOffset;
        shadow = SampleVirtualShadow(ForwardLightVirtualShadow(source.x) - 1u, ForwardLightKindDirectional, query)
                         .occluded
                     ? 0.0
                     : 1.0;
    }
#endif
    if (source.w > 0.0 && source.x >= 0.0) {
        const uint base = uint(source.x);
        const float4 parameters = ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + AtmosphereOpaqueShadowParametersRow];
        if (parameters.w > 0.0) {
            const float4x4 toClip = float4x4(
                ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base], ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + 1u],
                ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + 2u], ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + 3u]);
            const float4 clip = mul(float4(translated, 1.0), toClip);
            const float4 mapping = ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + AtmosphereOpaqueShadowMappingRow];
            const float4 bounds = ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + AtmosphereOpaqueShadowBoundsRow];
            const float4 atlas = ATMOSPHERE_OPAQUE_SHADOW_LIGHT_DATA[base + AtmosphereOpaqueShadowAtlasRow];
            const float2 ndc = clip.xy / clip.w;
            const float2 uv = float2(ndc.x * mapping.x + mapping.y, ndc.y * mapping.z + mapping.w);
            if (all(uv >= bounds.xy) && all(uv <= bounds.zw)) {
                const float stored = ATMOSPHERE_OPAQUE_SHADOW_ATLAS.Load(int3(int2(uv * atlas.x), 0));
                shadow = clip.z + atlas.w < stored ? 1.0 : 0.0;
            }
        }

        const float viewDepth = mul(float4(translated, 1.0), translatedWorldToView).z;
        const float fade = saturate(viewDepth * source.y + source.z);
        shadow = lerp(shadow, 1.0, fade * fade);
    }

    return shadow;
}

#endif
