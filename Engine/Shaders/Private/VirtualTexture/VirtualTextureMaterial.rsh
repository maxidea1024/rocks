// 머티리얼이 런타임 가상 텍스처를 읽는 함수다(Docs/Design/VirtualTexture 7.3절, 7.6절 — UE VirtualTextureCommon.ush의
// TextureVirtualSample 계열). 번역기가 만든 원문만 부른다. 가상 텍스처를 읽는 머티리얼의 원문이
// MATERIAL_USES_VIRTUAL_TEXTURE를 1로 정의하고 이 파일을 넣는다.
//
// slot 하나의 상수는 float4 일곱이다(7.2절): [0]–[2] VirtualTextureLookup, [3] 볼륨 원점의 tile과 높이의 범위,
// [4] 원점의 offset과 높이의 최솟값, [5] U축, [6] V축. 모두 0이면 꺼진 가상 텍스처이고 비어 있는 것으로 읽는다.
#pragma once

#include "/Engine/Private/Common/SharedSamplers.rsh"
#include "/Engine/Private/Material/MaterialDouble.rsh"
#include "/Engine/Private/Math/ExtendedPrecision.rsh"
#include "/Engine/Private/VirtualTexture/RuntimeVirtualTextureUnpack.rsh"
#include "/Engine/Private/VirtualTexture/VirtualTextureAdaptive.rsh"
#include "/Engine/Private/VirtualTexture/VirtualTextureCommon.rsh"
#include "/Engine/Private/VirtualTexture/VirtualTextureFeedback.rsh"

// 번역기가 넘기는 주소 방식이다(노드의 RuntimeVirtualTextureAddressMode와 같은 번호).
static const uint MaterialVirtualTextureClamp = 0u;
static const uint MaterialVirtualTextureWrap = 1u;
// 보기 모드가 긋는 페이지 경계선 폭의 상한이다(페이지의 비율).
static const float MaterialVirtualTextureMaxLine = 0.1;

// 보기 모드가 보일 읽기 하나다(9.1.5절 — VirtualTextureViewMode.rsh).
struct MaterialVirtualTextureView {
    // 지금까지 만난 읽기의 수다.
    uint count;
    // 요청한 level과 읽은 level의 차이다. 페이지가 없으면 가장 큰 값이다.
    uint difference;
    uint level;
    bool valid;
    // 페이지의 경계에 걸친 픽셀이다.
    bool border;
};

// 이 픽셀의 상태다. pass가 머티리얼을 계산하기 전에 채운다. 채우지 않으면 두 level을 섞고 피드백을 적지 않는다.
struct MaterialVirtualTextureState {
    // 두 level을 섞는 대신 level에 noise를 더해 하나만 읽는다.
    bool usesNoise;
    float noise;
    // 이 프레임에 피드백을 적는 픽셀이다.
    bool writesFeedback;
    VirtualTextureFeedback feedback;
    // view 사각형 안의 좌표다.
    uint2 pixel;
    // 지금까지 만난 요청 가운데 고른 하나와 만난 수다.
    uint request;
    uint requestCount;
    // 보기 모드일 때만 view를 채운다.
    bool showsReads;
    MaterialVirtualTextureView view;
};

static MaterialVirtualTextureState materialVirtualTextureState = (MaterialVirtualTextureState)0;

// 피드백은 픽셀마다 하나만 적는다. k번째 요청이 1/k의 확률로 앞의 것을 대신하면, 몇 번을 읽든 모두 같은 확률로 남는다.
void RecordMaterialVirtualTextureRequest(uint request) {
    if (!materialVirtualTextureState.writesFeedback) {
        return;
    }

    materialVirtualTextureState.requestCount += 1u;
    if (VirtualTextureFeedbackChoice(materialVirtualTextureState.feedback, materialVirtualTextureState.pixel,
                                     materialVirtualTextureState.requestCount) == 0u) {
        materialVirtualTextureState.request = request;
    }
}

// 읽기 가운데 차이가 가장 큰 것을 남긴다. 같으면 먼저 읽은 것이다.
void RecordMaterialVirtualTextureView(VirtualTextureLookup lookup, float4 gradients, uint requestedLevel,
                                      VirtualTexturePageSample page) {
    if (!materialVirtualTextureState.showsReads) {
        return;
    }

    const uint difference =
        page.valid ? page.level - min(page.level, requestedLevel) : VirtualTextureEntryLevelMask + 1u;
    const MaterialVirtualTextureView kept = materialVirtualTextureState.view;
    MaterialVirtualTextureView view = kept;
    if (kept.count == 0u || difference > kept.difference) {
        view.difference = difference;
        view.level = page.level;
        view.valid = page.valid;
        // 선은 화면의 한 픽셀이고 타일의 한 texel보다 가늘지 않다. 페이지가 아주 작게 보이면 색이 남도록 줄인다.
        const float2 pages = lookup.pages / float(1u << page.level);
        const float2 width =
            clamp((abs(gradients.xy) + abs(gradients.zw)) * pages, 1.0 / lookup.tileSize, MaterialVirtualTextureMaxLine);
        view.border = any(min(page.offset, 1.0 - page.offset) < width);
    }

    view.count = kept.count + 1u;
    materialVirtualTextureState.view = view;
}

// 세계 위치의 UV다. 원점을 뺀 뒤에는 볼륨 안의 거리라 float로 충분하다.
float2 MaterialVirtualTextureUv(MaterialDouble3 position, float4 originTile, float4 originOffset, float4 axisU,
                                float4 axisV) {
    const float3 offset = MaterialDoubleDemote(
        MaterialDoubleSubtract(position, MakeMaterialDouble3(originTile.xyz, originOffset.xyz)));
    return float2(dot(offset, axisU.xyz), dot(offset, axisV.xyz));
}

// 칸으로 나눈 가상 텍스처의 UV다. (높은 쪽 둘, 낮은 쪽 둘)이고 둘의 합이 좌표다. 페이지가 2^20개면 float 하나로는 texel을
// 가를 수 없다.
float4 MaterialAdaptiveVirtualTextureUv(MaterialDouble3 position, float4 originTile, float4 originOffset, float4 axisU,
                                        float4 axisV) {
    // tile의 차이는 정수이고 tile의 크기는 2의 거듭제곱이라 곱이 정확하다.
    ExtendedFloat3 tiles;
    tiles.high = (position.tile - originTile.xyz) * MaterialDoubleTileSize;
    tiles.low = (float3)0.0;
    ExtendedFloat3 offsets;
    TwoSum(position.offset, -originOffset.xyz, offsets.high, offsets.low);
    const ExtendedFloat3 offset = ExtendedAdd(tiles, offsets);
    const float2 u = ExtendedDot(offset, axisU.xyz);
    const float2 v = ExtendedDot(offset, axisV.xyz);
    return float4(u.x, v.x, u.y, v.y);
}

// 세계의 방향이나 변화량을 UV의 변화량으로 바꾼다.
float2 MaterialVirtualTextureUvDirection(float3 direction, float4 axisU, float4 axisV) {
    return float2(dot(direction, axisU.xyz), dot(direction, axisV.xyz));
}

// 섞을 두 level이다. blend가 0이면 첫 level만 읽는다.
struct MaterialVirtualTextureLevels {
    uint first;
    uint second;
    float blend;
    // 샘플러에 줄 미분이다.
    float4 gradients;
};

MaterialVirtualTextureLevels PickMaterialVirtualTextureLevels(VirtualTextureLookup lookup, float4 gradients, float mip,
                                                              bool isLevel) {
    float level;
    if (isLevel) {
        level = floor(mip + lookup.mipBias);
    } else {
        level = VirtualTextureLevel(lookup, gradients.xy, gradients.zw) + mip;
        if (materialVirtualTextureState.usesNoise) {
            level = floor(level + materialVirtualTextureState.noise);
        }
    }

    level = clamp(level, 0.0, float(lookup.maxLevel));
    MaterialVirtualTextureLevels levels;
    levels.first = uint(level);
    levels.second = min(levels.first + 1u, lookup.maxLevel);
    levels.blend = level - float(levels.first);
    // 미분이 0이면 샘플러가 비등방으로 거르지 않는다.
    levels.gradients = isLevel || lookup.maxAnisotropy <= 1.0 ? (float4)0.0 : gradients;
    return levels;
}

// 섞는 두 level을 번갈아 적는다. 한쪽만 적으면 다른 쪽이 끝내 오지 않는다.
bool TakesSecondMaterialVirtualTextureLevel(MaterialVirtualTextureLevels levels) {
    return levels.blend > 0.0 && VirtualTextureFeedbackTakesSecondLevel(materialVirtualTextureState.feedback,
                                                                        materialVirtualTextureState.pixel);
}

// 읽은 두 페이지의 값이다. 줄은 (두 level의 uv), (첫 level의 ddx, ddy), (둘째 level의 ddx, ddy), (페이지가 있으면 1, 섞는
// 비율, 0, 0)이다.
float4x4 PackMaterialVirtualTexturePages(VirtualTexturePageSample first, VirtualTexturePageSample second, float blend) {
    return float4x4(float4(first.uv, second.uv), float4(first.dx, first.dy), float4(second.dx, second.dy),
                    float4(first.valid ? 1.0 : 0.0, second.valid ? blend : 0.0, 0.0, 0.0));
}

// 페이지 테이블을 읽는다. gradients는 (ddx, ddy)이고 mip은 isLevel이면 읽을 level, 아니면 더하는 bias다. 결과는
// PackMaterialVirtualTexturePages의 것이다.
float4x4 LoadMaterialVirtualTexture(Texture2D<uint> pageTable, float4 pages, float4 tile, float4 pool, float2 uv,
                                    float4 gradients, float mip, uint addressMode, bool isLevel, bool hasFeedback) {
    const VirtualTextureLookup lookup = MakeVirtualTextureLookup(pages, tile, pool);
    if (!lookup.enabled) {
        return (float4x4)0.0;
    }

    const float2 address = addressMode == MaterialVirtualTextureWrap
                               ? min(frac(uv), VirtualTextureBelowOne)
                               : ClampVirtualTextureUv(lookup, uv);
    const MaterialVirtualTextureLevels levels = PickMaterialVirtualTextureLevels(lookup, gradients, mip, isLevel);
    const VirtualTexturePageSample first = LoadVirtualTexturePage(pageTable, lookup, address, levels.gradients.xy,
                                                                  levels.gradients.zw, levels.first);
    RecordMaterialVirtualTextureView(lookup, gradients, levels.first, first);
    VirtualTexturePageSample second = first;
    if (levels.blend > 0.0) {
        second = LoadVirtualTexturePage(pageTable, lookup, address, levels.gradients.xy, levels.gradients.zw,
                                        levels.second);
    }

    if (hasFeedback) {
        RecordMaterialVirtualTextureRequest(VirtualTextureRequestAt(
            lookup, address, TakesSecondMaterialVirtualTextureLevel(levels) ? levels.second : levels.first));
    }

    return PackMaterialVirtualTexturePages(first, second, levels.blend);
}

// 칸으로 나눈 페이지 테이블을 읽는다. uv는 MaterialAdaptiveVirtualTextureUv의 것이고 나머지는
// LoadMaterialVirtualTexture와 같다.
float4x4 LoadMaterialAdaptiveVirtualTexture(Texture2D<uint> pageTable, float4 pages, float4 tile, float4 pool,
                                            float4 uv, float4 gradients, float mip, uint addressMode, bool isLevel,
                                            bool hasFeedback) {
    const VirtualTextureLookup lookup = MakeVirtualTextureLookup(pages, tile, pool);
    if (!lookup.enabled) {
        return (float4x4)0.0;
    }

    const AdaptiveVirtualTexturePosition position =
        MakeAdaptiveVirtualTexturePosition(lookup, uv, addressMode == MaterialVirtualTextureWrap);
    const MaterialVirtualTextureLevels levels = PickMaterialVirtualTextureLevels(lookup, gradients, mip, isLevel);
    const AdaptiveVirtualTexturePlace firstPlace =
        FindAdaptiveVirtualTexturePlace(pageTable, lookup, position.page, levels.first);
    const VirtualTexturePageSample first = LoadAdaptiveVirtualTexturePage(
        pageTable, lookup, position, firstPlace, levels.gradients.xy, levels.gradients.zw);
    RecordMaterialVirtualTextureView(lookup, gradients, levels.first, first);
    AdaptiveVirtualTexturePlace secondPlace = firstPlace;
    VirtualTexturePageSample second = first;
    if (levels.blend > 0.0) {
        secondPlace = FindAdaptiveVirtualTexturePlace(pageTable, lookup, position.page, levels.second);
        second = LoadAdaptiveVirtualTexturePage(pageTable, lookup, position, secondPlace, levels.gradients.xy,
                                                levels.gradients.zw);
    }

    if (hasFeedback) {
        const bool takesSecond = TakesSecondMaterialVirtualTextureLevel(levels);
        RecordMaterialVirtualTextureRequest(takesSecond ? AdaptiveVirtualTextureRequestAt(lookup, secondPlace)
                                                        : AdaptiveVirtualTextureRequestAt(lookup, firstPlace));
    }

    return PackMaterialVirtualTexturePages(first, second, levels.blend);
}

// layer 하나를 읽는다. 비었으면 읽지 않고 0이다.
float4 SampleMaterialVirtualTexture(Texture2D<float4> layer, float4x4 page) {
    if (page[3].x == 0.0) {
        return (float4)0.0;
    }

    float4 value = layer.SampleGrad(SharedClampSampler, page[0].xy, page[1].xy, page[1].zw);
    if (page[3].y > 0.0) {
        value = lerp(value, layer.SampleGrad(SharedClampSampler, page[0].zw, page[2].xy, page[2].zw), page[3].y);
    }

    return value;
}

// 속성마다의 풀기다. 비었으면 1.2절 21의 값이다. first와 second는 C++ VirtualTextureLayersOf가 정한 layer의 값이다.
float3 MaterialVirtualTextureBaseColor(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? (float3)0.0 : UnpackRuntimeVirtualTextureBaseColor(content, first);
}

float MaterialVirtualTextureSpecular(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? 0.5 : first.r;
}

float MaterialVirtualTextureRoughness(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? 0.5 : first.g;
}

float3 MaterialVirtualTextureNormal(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? float3(0.0, 0.0, 1.0) : UnpackRuntimeVirtualTextureNormal(content, first, second);
}

// height는 (범위, 최솟값)이다.
float MaterialVirtualTextureWorldHeight(uint content, float4x4 page, float4 first, float4 second, float2 height) {
    return page[3].x == 0.0 ? 0.0 : first.r * height.x + height.y;
}

float MaterialVirtualTextureMask(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? 1.0 : first.a;
}

float MaterialVirtualTextureDisplacement(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? 0.0 : first.r;
}

float4 MaterialVirtualTextureMask4(uint content, float4x4 page, float4 first, float4 second) {
    return page[3].x == 0.0 ? (float4)0.0 : first;
}
