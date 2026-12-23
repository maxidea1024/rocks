// 후처리 머티리얼의 scene 공급이다(Docs/Design/Renderer 51.9.6절 PP6c — UE PostProcessMaterialShaders.usf·
// MaterialTemplate.ush POST_PROCESS_MATERIAL 갈래). MaterialPassSceneSupply.rsh 뒤에 include하고, 후처리 입력을 아는
// 함수로 그 매크로를 바꾼다.
//
// 입력 칸은 열이다: 0–4 = PostProcessInput0–4, 5–9 = 사용자 텍스처 0–4. 칸마다 사각형과 텍스처 크기가 다르다. 그 밖의
// scene texture id는 view buffer 좌표를 쓴다. PostMaterialPixel이 PostMaterialViewportUv·PostMaterialPixelPosition을
// Evaluate* 전에 채운다.
#pragma once

#include "/Engine/Generated/RendererShaders/PostMaterialConstants.rsh"
#include "/Engine/Private/BasePass/VelocityEncoding.rsh"

static float2 PostMaterialViewportUv;
static float2 PostMaterialPixelPosition;

static const uint PostMaterialInputFirstId = 14u;
static const uint PostMaterialInputCount = 5u;
static const uint PostMaterialUserFirstId = 32u;
static const uint PostMaterialSlotCount = 10u;

// scene texture id의 입력 칸이다(후처리 입력이 아니면 PostMaterialSlotCount).
uint PostMaterialSlotOf(uint sceneTextureId) {
    uint slot = PostMaterialSlotCount;
    if (sceneTextureId >= PostMaterialInputFirstId &&
        sceneTextureId < PostMaterialInputFirstId + PostMaterialInputCount) {
        slot = sceneTextureId - PostMaterialInputFirstId;
    } else if (sceneTextureId >= PostMaterialUserFirstId &&
               sceneTextureId < PostMaterialUserFirstId + PostMaterialInputCount) {
        slot = sceneTextureId - PostMaterialUserFirstId + PostMaterialInputCount;
    }

    return slot;
}

// viewport UV → 그 텍스처의 UV다(UE ViewportUVToSceneTextureUV — clamp 없음).
float2 PostMaterialTextureUvOf(float2 viewportUv, uint sceneTextureId) {
    const uint slot = PostMaterialSlotOf(sceneTextureId);
    float2 uv = MaterialPassViewportUvToBufferUv(viewportUv);
    if (slot < PostMaterialSlotCount) {
        const float4 region = postMaterialRegions[slot];
        uv = (viewportUv * region.zw + region.xy) * postMaterialExtents[slot].zw;
    }

    return uv;
}

// UE ClampSceneTextureUV다(사각형 안 texel 중심 범위).
float2 PostMaterialClampUvOf(float2 uv, uint sceneTextureId) {
    const uint slot = PostMaterialSlotOf(sceneTextureId);
    float2 clamped = MaterialPassClampToBufferBilinear(uv);
    if (slot < PostMaterialSlotCount) {
        const float4 region = postMaterialRegions[slot];
        const float2 inverse = postMaterialExtents[slot].zw;
        clamped = clamp(uv, (region.xy + 0.5) * inverse, (region.xy + region.zw - 0.5) * inverse);
    }

    return clamped;
}

// UE GetSceneTextureViewSize다: (크기, 역수).
float4 PostMaterialTextureViewSizeOf(uint sceneTextureId) {
    const uint slot = PostMaterialSlotOf(sceneTextureId);
    float4 size = float4(renderSize, invRenderSize);
    if (slot < PostMaterialSlotCount) {
        size = float4(postMaterialRegions[slot].zw, 1.0 / postMaterialRegions[slot].zw);
    }

    return size;
}

// 입력 칸의 표본이다. 샘플러는 모두 bilinear clamp라 filtered가 거짓이면 texel 중심으로 옮겨 읽는다(point와 같은 값).
float4 PostMaterialSampleSlot(uint slot, float2 uv, bool filtered) {
    const float4 extent = postMaterialExtents[slot];
    const float2 at = filtered ? uv : (floor(uv * extent.xy) + 0.5) * extent.zw;
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (slot == 0u) {
        value = postMaterial_input0.SampleLevel(postMaterial_input0Sampler, at, 0.0);
    } else if (slot == 1u) {
        value = postMaterial_input1.SampleLevel(postMaterial_input1Sampler, at, 0.0);
    } else if (slot == 2u) {
        value = postMaterial_input2.SampleLevel(postMaterial_input2Sampler, at, 0.0);
    } else if (slot == 3u) {
        value = postMaterial_input3.SampleLevel(postMaterial_input3Sampler, at, 0.0);
    } else if (slot == 4u) {
        value = postMaterial_input4.SampleLevel(postMaterial_input4Sampler, at, 0.0);
    } else if (slot == 5u) {
        value = postMaterial_user0.SampleLevel(postMaterial_user0Sampler, at, 0.0);
    } else if (slot == 6u) {
        value = postMaterial_user1.SampleLevel(postMaterial_user1Sampler, at, 0.0);
    } else if (slot == 7u) {
        value = postMaterial_user2.SampleLevel(postMaterial_user2Sampler, at, 0.0);
    } else if (slot == 8u) {
        value = postMaterial_user3.SampleLevel(postMaterial_user3Sampler, at, 0.0);
    } else {
        value = postMaterial_user4.SampleLevel(postMaterial_user4Sampler, at, 0.0);
    }

    return value;
}

// UE PostProcessVelocityLookup이다: NDC 이동량(지금 − 이전, y 위쪽). velocity를 쓰지 않은 texel은 깊이와 카메라
// 행렬로 만든다.
float2 PostMaterialVelocityAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    const int3 texel = MaterialPassScenePointTexel(bufferUv, width, height);
    const float deviceZ = sceneDepth.Load(texel);
    const float2 viewportUv = (bufferUv / invBufferSize - viewRectMin) * invRenderSize;
    const float4 clip = float4(viewportUv.x * 2.0 - 1.0, 1.0 - viewportUv.y * 2.0, deviceZ, 1.0);
    const float4 previousClip = mul(clip, postMaterialClipToPrevClip);
    float2 motion = clip.xy - previousClip.xy / previousClip.w;
    if (postMaterialFlags.x != 0u) {
        const float2 encoded = postMaterial_velocity.Load(texel).xy;
        // 저장 값은 (이전 − 지금) viewport UV다.
        motion = encoded.x < VelocityNotWrittenMarker ? encoded * float2(-2.0, 2.0) : motion;
    }

    return motion;
}

float4 PostMaterialLookupAt(float2 uv, uint sceneTextureId, bool filtered) {
    const uint slot = PostMaterialSlotOf(sceneTextureId);
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (slot < PostMaterialSlotCount) {
        value = PostMaterialSampleSlot(slot, uv, filtered);
    } else if (sceneTextureId == SceneTextureIdVelocity) {
        value = float4(PostMaterialVelocityAtUv(uv), 0.0, 0.0);
    } else {
        value = MaterialPassSceneTextureLookupAt(uv, sceneTextureId, filtered);
    }

    return value;
}

// 노출 배율이다(UE EyeAdaptationLookup — 텍스처가 없으면 preExposure).
float PostMaterialEyeAdaptation() {
    return postMaterialFlags.y != 0u ? postMaterial_exposure.Load(int3(0, 0, 0)).x : preExposure;
}

#undef MaterialPassViewportUv
#undef MaterialPassPixelPosition
#undef MaterialPassSceneTextureDefaultUv
#undef MaterialPassSceneTextureUvFromViewportUv
#undef MaterialPassSceneTextureClampUv
#undef MaterialPassSceneTextureLookup
#undef MaterialPassSceneTextureViewSize

#define MaterialPassViewportUv(c) PostMaterialViewportUv
#define MaterialPassPixelPosition(c) PostMaterialPixelPosition
#define MaterialPassSceneTextureDefaultUv(c, a0) PostMaterialTextureUvOf(PostMaterialViewportUv, (uint)(a0))
#define MaterialPassSceneTextureUvFromViewportUv(c, a0, a1)                                                  \
    PostMaterialClampUvOf(PostMaterialTextureUvOf((a0), (uint)(a1)), (uint)(a1))
#define MaterialPassSceneTextureClampUv(c, a0, a1) PostMaterialClampUvOf((a0), (uint)(a1))
#define MaterialPassSceneTextureLookup(c, a0, a1, a2) PostMaterialLookupAt((a0), (uint)(a1), (a2))
#define MaterialPassSceneTextureViewSize(c, a0) PostMaterialTextureViewSizeOf((uint)(a0))
#define MaterialPassEyeAdaptation(c) PostMaterialEyeAdaptation()
// UE InverseExposureLerp다: 노출의 −a 제곱(a 0이면 1, 1이면 1 ÷ 노출).
#define MaterialPassEyeAdaptationInverse(c, a0) exp(-(a0) * log(PostMaterialEyeAdaptation()))
