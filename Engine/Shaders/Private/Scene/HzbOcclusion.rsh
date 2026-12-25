// 상자 하나를 clip 공간으로 투영하고 HZB로 가려졌는지 보는 식이다(Docs/Design/Renderer 27.3절, UE
// NaniteHZBCull.ush의 BoxCullFrustum·GetScreenRect(발자국 4)·MipLevelForRect·IsVisibleHZB(4×4)). CPU 참조
// Renderer/OcclusionCull.h가 같은 식이다. 인스턴스 가림(InstanceOcclusionCull.rsf)과 Polyte culling이 쓴다.
//
// HZB는 원점이 view 사각형의 시작점인 furthest 피라미드이고 mip 0은 화면의 반 크기다. 깊이는 reversed-Z다.
// Load(명시 mip, mip 크기로 clamp)로 읽는다(샘플러 없음 — GLES R32F 필터 불가 형식).
//
// 사용 예:
//   const HzbBox box = HzbProjectBox(transform, camera, center, extent);
//   if (box.between && !box.crossesNear) {
//       visible = HzbRectVisible(hzb, HzbRectOf(box, camera.viewSize), camera.hzbSize, camera.hzbMips);
//   }
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"

static const uint HzbFootprint = 4u;

// 물체의 변환이다: 위치 상위와, local → 상대 world 3×4 행렬의 열 셋(GpuSceneRead.rsh와 같다).
struct HzbObject {
    float3 positionHigh;
    float4 column0;
    float4 column1;
    float4 column2;
};

struct HzbCamera {
    float4x4 translatedToClip;
    float3 positionHigh;
    float3 positionLow;
    // viewToClip의 M22·M32다.
    float2 projection;
    bool ortho;
    // 거짓이면 가까운 평면으로 자르지 않는다(직교만).
    bool nearClip;
    int2 viewSize;
    int2 hzbSize;
    uint hzbMips;
};

// 투영한 상자다. xy는 −1–1, z는 device 깊이다.
struct HzbBox {
    float3 rectMin;
    float3 rectMax;
    bool crossesNear;
    // 가까운 평면과 먼 평면 사이에 조금이라도 있다. 화면 옆은 보지 않는다.
    bool between;
    // 화면의 네 옆면 가운데 하나의 바깥에 모두 있다.
    bool outside;
};

// 화면 픽셀(양 끝을 포함한다)이다.
struct HzbRect {
    int4 pixels;
    // 픽셀 중심을 하나라도 덮는다. 아니면 그려지는 픽셀이 없다.
    bool coversPixel;
    float depth;
};

// value 이상의 가장 작은 fp16 값이다(음이 아닌 값 — BuildHzb.rsf RoundUpF16과 같다).
float HzbRoundUpF16(float value) {
    if (value < 6.103515625e-05) {
        return ceil(value * 16777216.0) / 16777216.0;
    }

    const uint bits = asuint(value);
    const uint down = bits & ~0x1FFFu;
    return asfloat(down == bits ? bits : down + 0x2000u);
}

// 가장 높은 1 비트 번호(0이면 −1)다.
int HzbFirstBitHigh(int value) {
    return value <= 0 ? -1 : (int)firstbithigh((uint)value);
}

// 카메라에 상대적인 world 위치다(GpuSceneRead.rsh의 위치 식과 같다).
float3 HzbTranslatedPosition(HzbObject object, HzbCamera camera, float3 local) {
    const float4 homogeneous = float4(local, 1.0);
    const float3 relative =
        float3(dot(homogeneous, object.column0), dot(homogeneous, object.column1), dot(homogeneous, object.column2));
    return (object.positionHigh - camera.positionHigh) + (relative - camera.positionLow);
}

// 축마다의 배율이다.
float3 HzbAxisScale(HzbObject object) {
    // Polyte의 LOD 비교가 pass마다 같은 값을 얻어야 해서 precise다.
    precise const float3 scale = float3(length(float3(object.column0.x, object.column1.x, object.column2.x)),
                                        length(float3(object.column0.y, object.column1.y, object.column2.y)),
                                        length(float3(object.column0.z, object.column1.z, object.column2.z)));
    return scale;
}

// local 상자를 world 길이(cm)만큼 늘리는 양이다(Renderer 53.5절, UE PadLocalBounds — 배율 0인 축은 늘리지 않는다).
float3 HzbLocalPad(float3 axisScale, float worldPad) {
    return float3(axisScale.x > 0.0 ? worldPad / axisScale.x : 0.0, axisScale.y > 0.0 ? worldPad / axisScale.y : 0.0,
                  axisScale.z > 0.0 ? worldPad / axisScale.z : 0.0);
}

HzbBox HzbProjectBox(HzbObject object, HzbCamera camera, float3 center, float3 extent) {
    float minW = 1e30;
    float maxW = -1e30;
    // xy는 UE처럼 (+1, +1)·(−1, −1)에서 시작한다(saturate 뒤 같다). z는 직교에서 모서리로 정한다.
    float3 rectMin = float3(1.0, 1.0, 1.0e30);
    float3 rectMax = float3(-1.0, -1.0, -1.0e30);
    // 옆면 넷마다 모든 모서리가 바깥이면 양수로 남는다.
    float4 sides = float4(1.0, 1.0, 1.0, 1.0);
    for (uint corner = 0u; corner < 8u; ++corner) {
        const float3 local = center + float3((corner & 1u) != 0u ? extent.x : -extent.x,
                                             (corner & 2u) != 0u ? extent.y : -extent.y,
                                             (corner & 4u) != 0u ? extent.z : -extent.z);
        const float4 clip = mul(float4(HzbTranslatedPosition(object, camera, local), 1.0), camera.translatedToClip);
        minW = min(minW, clip.w);
        maxW = max(maxW, clip.w);
        sides = min(sides, float4(clip.xy, -clip.xy) - clip.w);
        const float3 projected = clip.xyz / clip.w;
        rectMin = min(rectMin, projected);
        rectMax = max(rectMax, projected);
    }

    HzbBox box;
    if (camera.ortho) {
        box.crossesNear = camera.nearClip && rectMax.z > 1.0;
        box.between = rectMax.z > 0.0 && (!camera.nearClip || rectMin.z < 1.0);
    } else {
        const float minZ = maxW * camera.projection.x + camera.projection.y;
        const float maxZ = minW * camera.projection.x + camera.projection.y;
        box.crossesNear = minW <= maxZ;
        box.between = maxW > minZ && 0.0 < maxZ;
        if (minW <= 0.0 && maxW > 0.0) {
            rectMin = float3(-1.0, -1.0, -1.0);
            rectMax = float3(1.0, 1.0, 1.0);
        } else {
            rectMin.z = minZ / maxW;
            rectMax.z = maxZ / minW;
        }
    }

    box.rectMin = rectMin;
    box.rectMax = rectMax;
    box.outside = any(sides > 0.0);
    return box;
}

HzbRect HzbRectOf(HzbBox box, int2 viewSize) {
    const float4 uv = saturate(float4(box.rectMin.xy, box.rectMax.xy) * float2(0.5, -0.5).xyxy + 0.5).xwzy;
    HzbRect rect;
    rect.pixels = int4(uv * float4(viewSize.xy, viewSize.xy) + float4(0.5, 0.5, -0.5, -0.5));
    rect.pixels.xy = max(rect.pixels.xy, int2(0, 0));
    rect.pixels.zw = min(rect.pixels.zw, viewSize - 1);
    rect.coversPixel = all(rect.pixels.zw >= rect.pixels.xy);
    rect.depth = HzbRoundUpF16(box.rectMax.z);
    return rect;
}

// 사각형이 HZB보다 앞에 있는가다. 가려졌는지 알 수 없으면 참이다.
bool HzbRectVisible(Texture2D<float> hzb, HzbRect rect, int2 hzbMip0Size, uint hzbMips) {
    int4 texels = int4(rect.pixels.xy, max(rect.pixels.xy, rect.pixels.zw)) >> 1;
    // UE MipLevelForRect(발자국 4).
    const int maxOffset = (int)HzbFootprint - 1;
    int level = max(max(HzbFirstBitHigh(texels.z - texels.x), HzbFirstBitHigh(texels.w - texels.y)) - 1, 0);
    level += any((texels.zw >> level) - (texels.xy >> level) > maxOffset) ? 1 : 0;
    // 사각형이 HZB 크기 이하라 mip은 피라미드 안이다. 넘으면(계약 밖) 4×4가 사각형을 다 덮지 못하므로
    // 자르지 않고 보임으로 둔다(보수 — 27.3절).
    const bool readable = level <= (int)hzbMips - 1;
    float minimum = 0.0;
    if (readable) {
        texels >>= level;
        const int2 size = max(hzbMip0Size >> level, int2(1, 1));
        for (uint j = 0u; j < HzbFootprint; ++j) {
            const int y = min(min(texels.y + (int)j, texels.w), size.y - 1);
            for (uint i = 0u; i < HzbFootprint; ++i) {
                const int x = min(min(texels.x + (int)i, texels.z), size.x - 1);
                const float depth = hzb.Load(int3(x, y, level));
                minimum = (i == 0u && j == 0u) ? depth : min(minimum, depth);
            }
        }
    }

    // reversed-Z: 상자의 가장 가까운 깊이(올림)가 4×4의 가장 먼 깊이 이상이면 보인다.
    return !readable || rect.depth >= minimum;
}
