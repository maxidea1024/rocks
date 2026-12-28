// 편집 보기 모드 Lightmap Density의 색이다(Docs/Design/Ignis 14.19.3절, UE LightMapDensityShader.usf). 물체의
// 라이트맵 texel 크기를 이상값(초록)보다 성긴 쪽은 파랑, 촘촘한 쪽은 빨강으로 보이고 texel 격자를 얹는다. CPU
// 참조는 ReferenceLightmapDensityColor(LightmapDensitySettings.h)다. GpuSceneRead.rsh 뒤에 include한다.
#pragma once

#include "/Engine/Generated/RendererShaders/SceneConstants.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"

// 라이트맵을 받지 않는 물체와 고른 물체의 색이다(UE LightMapDensityVertexMappedColor·LightMapDensitySelectedColor).
static const float3 LightmapDensityUnmappedColor = float3(0.65, 0.65, 0.25);
static const float3 LightmapDensitySelectedColor = float3(1.0, 0.2, 1.0);
// 표면 넓이(cm²)의 하한이다(UE).
static const float LightmapDensityMinSurfaceArea = 1.0e-8;
// 번갈아 놓는 texel의 밝기다. 앞은 1이다.
static const float LightmapDensityGridDark = 0.7;
// 격자 거르기 폭의 하한(texel)이다(0으로 나누지 않는다).
static const float LightmapDensityMinGridWidth = 1.0e-4;

// density는 화소의 texel 넓이 ÷ 표면 넓이(texel² ÷ cm²)이고 기준 둘은 한 변 밀도(texel ÷ cm)의 제곱이다.
float3 LightmapDensityTint(float density, float idealSquared, float maxSquared) {
    const float clamped = min(density, maxSquared);
    const float reached = clamped / idealSquared;
    const float over = (clamped - idealSquared) / (maxSquared - idealSquared);
    return clamped > idealSquared ? float3(over, 1.0 - over, 0.0) : float3(0.0, reached, 1.0 - reached);
}

// 바둑판 격자의 밝기다. texel이 화소보다 작아지면 화소 폭으로 평균해 (1 + LightmapDensityGridDark) ÷ 2가 된다.
float LightmapDensityGrid(float2 texel, float2 texelDdx, float2 texelDdy) {
    const float2 width = max(abs(texelDdx) + abs(texelDdy), LightmapDensityMinGridWidth);
    // 주기 2인 네모 파의 폭 width 평균이다(축마다 −1..1).
    const float2 wave =
        2.0 *
        (abs(frac((texel - 0.5 * width) * 0.5) - 0.5) - abs(frac((texel + 0.5 * width) * 0.5) - 0.5)) / width;
    return lerp(1.0, LightmapDensityGridDark, 0.5 - 0.5 * wave.x * wave.y);
}

// 보기 모드 Lightmap Texels(Ignis 14.19.6절)의 색이다. 번호는 RenderLightmapTexelMark다: 할당 밖 자홍, 빈 texel
// 파랑, 유효 초록, 무효 빨강, 여백 회색, 모름 흰색.
static const uint LightmapTexelMarkUnknown = 5u;
static const float3 LightmapTexelMarkColors[6] = {
    float3(1.0, 0.0, 1.0), float3(0.0, 0.0, 1.0), float3(0.0, 1.0, 0.0),
    float3(1.0, 0.0, 0.0), float3(0.5, 0.5, 0.5), float3(1.0, 1.0, 1.0),
};

// atlas의 texel 하나의 상태다. 버퍼(typed uint)의 배치는 RenderLightmapTexelTable.h다.
uint LoadLightmapTexelMark(GpuSceneLightmapTexels texels, float2 texel) {
    uint mark = LightmapTexelMarkUnknown;
    if (texels.atlasIndex < lightmapTexelMarks[0u]) {
        const uint row = 1u + texels.atlasIndex * 2u;
        const uint2 entry = uint2(lightmapTexelMarks[row], lightmapTexelMarks[row + 1u]);
        if (entry.x != 0u && entry.y == (texels.atlasSize.x | (texels.atlasSize.y << 16u))) {
            // 가장자리 화소의 보간은 atlas 밖으로 나갈 수 있다.
            const uint2 position = (uint2)clamp(texel, float2(0.0, 0.0), float2(texels.atlasSize) - 1.0);
            const uint index = position.y * texels.atlasSize.x + position.x;
            mark = (lightmapTexelMarks[entry.x + index / 8u] >> (index % 8u * 4u)) & 15u;
        }
    }

    return min(mark, LightmapTexelMarkUnknown);
}

// 물체의 상태 색이다. atlas가 없고 상태도 없는 물체는 라이트맵을 받지 않는 색이다.
float3 LightmapTexelMarkColor(uint instanceIndex, float2 texel) {
    const GpuSceneLightmapTexels texels = LoadGpuSceneLightmapTexels(instanceIndex);
    uint mark = texels.objectMark;
    if (texels.hasAtlas) {
        mark = LoadLightmapTexelMark(texels, texel);
    }

    const bool hasMark = texels.hasAtlas || mark != 0u;
    return hasMark ? LightmapTexelMarkColors[min(mark, LightmapTexelMarkUnknown)] : LightmapDensityUnmappedColor;
}

// PS에서만 부른다(화면 미분). isMapped가 거짓이면 texel은 쓰지 않는다. Lightmap Texels 보기에서는 밀도 대신 texel
// 상태의 색이고, 고른 물체를 따로 칠하지 않는다.
float3 LightmapDensityColor(uint instanceIndex, bool isMapped, float2 texel, float3 translatedWorldPosition) {
    const float2 texelDdx = ddx(texel);
    const float2 texelDdy = ddy(texel);
    const float surfaceArea = length(cross(ddx(translatedWorldPosition), ddy(translatedWorldPosition)));
    const float texelArea = abs(texelDdx.x * texelDdy.y - texelDdx.y * texelDdy.x);
    float3 color = LightmapDensityUnmappedColor;
    float grid = 1.0;
    if (isMapped) {
        color = LightmapDensityTint(texelArea / max(surfaceArea, LightmapDensityMinSurfaceArea),
                                    asfloat(lightmapDensityIdealSquaredBits), asfloat(lightmapDensityMaxSquaredBits));
        grid = LightmapDensityGrid(texel, texelDdx, texelDdy);
    }

    const uint flags = LoadGpuSceneInstance(instanceIndex).flags;
    if (viewMode == ViewModeLightmapTexels) {
        color = LightmapTexelMarkColor(instanceIndex, texel);
    } else if ((flags & GpuSceneInstanceFlagEditorSelected) != 0u) {
        color = LightmapDensitySelectedColor;
    }

    return color * grid;
}
