// surface cache 간접광(radiosity) CS들이 함께 쓰는 자원과 함수다(Docs/Design/Renderer 37.5k절 — UE LumenRadiosity.ush).
// 파라미터 묶음은 RadiaRadiosity다. 위치는 첫 Radia view(공유 상수 View의 view)의 카메라에 상대적인 world(cm)다.
//
// 낱말: "probe"는 카드 texel을 probe 간격으로 나눈 칸 하나이고, 칸 안의 texel 하나에서 반구로 광선을 쏜다. "광선 칸"은
// 반구를 나눈 칸 하나다. "광선 블록"은 타일 하나의 모든 광선 칸을 담은 정사각형이다.
//
// root 상수 RadiaRadiosityRoot: radiosityControl = (view 수, 추적하는 view, 타일 목록의 상한, 임시 텍스처 한 줄의 타일 수),
// radiosityLayout = (probe 간격의 log2, 반구 해상도, 타일 한 변의 probe 수, 광선 블록 한 변의 칸 수), radiosityOptions =
// (시간 누적의 길이, 고정한 순서 + 1(0이면 고정하지 않는다), 필터가 읽는 이웃 수(0·4·13), 1이면 평면으로 거른다),
// radiosityTrace = (표면에서 띄우는 거리(cm), 맞기 시작하는 거리(cm), 최대 거리(cm), 한 광선의 가장 큰 밝기),
// radiosityScale = (고정 노출 배율, atlas 한 변의 texel 수, 평면 무게의 배율, 시간 누적을 하면 1),
// radiosityHistory = (광선과 SH 계수를 만든 프레임 + 1, 0, 0, 0)이다. 광선 추적은 일부를 다르게 쓴다
// (RadiaRadiosityRayTrace.rsf).
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Generated/RendererShaders/RadiaRadiosityParameters.rsh"
#include "/Engine/Generated/RendererShaders/RadiaRadiosityConstants.rsh"
#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Radia/RadiaLightingCommon.rsh"
#include "/Engine/Private/Radia/RadiaLightingPriority.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceCommon.rsh"

// probe가 쓰는 texel의 순서를 정하는 씨앗이다.
static const uint2 RadiosityJitterSeed = uint2(0x6B43u, 0xA9B4u);
// 평면 무게가 이보다 크면 같은 면으로 본다.
static const float RadiosityPlaneThreshold = 0.01;

struct RadiosityTile {
    uint pageIndex;
    RadiaCardData card;
    RadiaCardPageData page;
    // 카드 가운데의 위치다.
    float3 cardPosition;
    // 페이지와 atlas의 왼쪽 위에서 잰 타일의 왼쪽 위다.
    uint2 pageTexel;
    uint2 atlasTexel;
    // 이 페이지의 간접광을 비춘 횟수(이번을 포함한다)와 시간 누적에 센 수다.
    uint count;
    uint history;
};

RadiosityTile LoadRadiosityTile(uint index) {
    const uint packed = radiaTileList.Load(index * 4u);
    RadiosityTile tile;
    tile.pageIndex = RadiaTilePage(packed);
    tile.page = LoadRadiaCardPage(tile.pageIndex);
    tile.card = LoadRadiaCard(tile.page.card);
    tile.cardPosition = RadiaCardFromView(tile.card, 0u);
    tile.pageTexel = RadiaTileCoordinate(packed) * RadiaLightingTileSize;
    tile.atlasTexel = RadiaCardPageCorner(tile.page, RadiaRadiosityRoot.radiosityScale.y) + tile.pageTexel;
    const uint counted =
        radiaPageUpdateList.Load((tile.pageIndex * RadiaPageUpdateUints + RadiaPageIndirectCount) * 4u);
    tile.count = counted & RadiaPageCountMask;
    tile.history = counted >> RadiaPageHistoryShift;
    return tile;
}

// 시간 누적의 길이로 되풀이하는 순서다.
uint RadiosityFrame(uint count) {
    const uint4 options = RadiaRadiosityRoot.radiosityOptions;
    return (options.y != 0u ? options.y - 1u : count) % options.x;
}

// probe 칸 안에서 광선을 쏘는 texel이다([0, 간격)).
uint2 RadiosityJitter(uint count) {
    const float2 offset =
        Hammersley16(RadiosityFrame(count), RadiaRadiosityRoot.radiosityOptions.x, RadiosityJitterSeed);
    return uint2(offset * float(1u << RadiaRadiosityRoot.radiosityLayout.x));
}

// 페이지의 왼쪽 위 texel이 카드의 그 단계에서 있는 자리다.
uint2 RadiosityPageInCard(RadiaCardPageData page) {
    return uint2(page.cardRect.xy * float2(page.levelTiles * RadiaSceneTileSize) + 0.5);
}

struct RadiositySurface {
    bool valid;
    float3 position;
    float3 normal;
};

// 페이지의 texel에 있는 표면이다. cardPosition은 카드 가운데의 위치다.
RadiositySurface LoadRadiositySurface(RadiaCardData card, float3 cardPosition, RadiaCardPageData page, uint2 texel) {
    const int3 source = int3(int2(RadiaCardPageCorner(page, RadiaRadiosityRoot.radiosityScale.y) + texel), 0);
    const float depth = radiaSurfaceDepth.Load(source).x;
    const float3 onCard = RadiaCardPosition(card, RadiaCardPageUv(page, texel), depth);
    const float3 normal = DecodeRadiaSurfaceNormal(radiaSurfaceNormal.Load(source).xy);
    RadiositySurface surface;
    surface.valid = RadiaSurfaceValid(depth);
    surface.position = cardPosition + RadiaCardToWorld(card, onCard);
    surface.normal = normalize(RadiaCardToWorld(card, normal));
    return surface;
}

struct RadiosityProbe {
    // 이 단계 안에 있고, 지금 atlas에 간접광을 비춘 페이지이고, 표면이 있는가다. 거짓이면 나머지는 뜻이 없다.
    bool valid;
    RadiositySurface surface;
    // probe atlas의 자리다.
    uint2 atlasProbe;
};

// 타일이 속한 단계의 probe 좌표 하나를 찾는다. 다른 페이지에 있을 수 있다.
RadiosityProbe FindRadiosityProbe(RadiosityTile tile, int2 probe) {
    const uint shift = RadiaRadiosityRoot.radiosityLayout.x;
    const uint2 levelTexels = tile.page.levelTiles * RadiaSceneTileSize;
    RadiosityProbe found;
    found.valid = false;
    found.surface.valid = false;
    found.surface.position = float3(0.0, 0.0, 0.0);
    found.surface.normal = float3(0.0, 0.0, 1.0);
    found.atlasProbe = uint2(0u, 0u);
    if (all(probe >= 0) && all(uint2(probe) < (levelTexels >> shift))) {
        const uint2 first = uint2(probe) << shift;
        const uint2 pageInLevel = first / RadiaScenePageSize;
        // 페이지 하나를 나눠 쓰는 단계는 한 페이지다.
        const uint pagesPerRow = max(levelTexels.x / RadiaScenePageSize, 1u);
        const uint pageIndex = tile.page.levelPageOffset + pageInLevel.y * pagesPerRow + pageInLevel.x;
        const RadiaCardPageData page = LoadRadiaCardPage(pageIndex);
        const uint2 updated =
            radiaPageUpdateList.Load2((pageIndex * RadiaPageUpdateUints + RadiaPageIndirectFrame) * 4u);
        const uint2 texel =
            first - pageInLevel * RadiaScenePageSize + RadiosityJitter(updated.y & RadiaPageCountMask);
        const bool traced = updated.x != 0u && updated.x >= RadiaRadiosityRoot.radiosityHistory.x;
        if (page.mapped && traced && all(texel < page.size)) {
            found.surface = LoadRadiositySurface(tile.card, tile.cardPosition, page, texel);
            found.valid = found.surface.valid;
            found.atlasProbe = (RadiaCardPageCorner(page, RadiaRadiosityRoot.radiosityScale.y) + texel) >> shift;
        }
    }

    return found;
}

// 광선 칸의 world 방향이다. probe는 그 단계의 probe 좌표, cell은 반구의 칸이다. 균일 분포(1 ÷ 2π)다.
float3 RadiosityRayDirection(RadiosityTile tile, float3 normal, uint2 probe, uint2 cell) {
    const uint period = RadiaRadiosityRoot.radiosityOptions.x;
    const uint2 seed = HashPcg3D16(int3(int2(probe), int(tile.page.card))).xy;
    const float2 offset = Hammersley16(RadiosityFrame(tile.count), period, seed);
    const float3 local =
        UniformHemisphere((float2(cell) + offset) / float(RadiaRadiosityRoot.radiosityLayout.y));
    float3 tangent = float3(1.0, 0.0, 0.0);
    float3 bitangent = float3(0.0, 1.0, 0.0);
    BuildOrthonormalBasis(normal, tangent, bitangent);
    return tangent * local.x + bitangent * local.y + normal * local.z;
}

// 두 표면이 같은 면에 있으면 1이다(UE CalculatePlaneWeight).
float RadiosityPlaneWeight(RadiositySurface surface, float3 position) {
    float weight = 1.0;
    if (RadiaRadiosityRoot.radiosityOptions.w != 0u) {
        const float3 offset = position - surface.position;
        const float off = max(abs(dot(offset, surface.normal)) / (length(offset) + 0.01), 0.1);
        weight = exp2(-RadiaRadiosityRoot.radiosityScale.z * off * off) > RadiosityPlaneThreshold ? 1.0 : 0.0;
    }

    return weight;
}

// 광선 블록 하나를 thread 64개씩 나눈 묶음 수다.
uint RadiosityGroupsPerTile() {
    const uint side = RadiaRadiosityRoot.radiosityLayout.w;
    return (side * side + 63u) / 64u;
}

struct RadiosityRay {
    // 목록의 타일 번호와, 광선 블록 안의 칸이다. inside가 거짓이면 뜻이 없다.
    bool inside;
    uint tileIndex;
    uint2 cellInBlock;
};

RadiosityRay LocateRadiosityRay(uint group, uint thread) {
    const uint side = RadiaRadiosityRoot.radiosityLayout.w;
    const uint perTile = RadiosityGroupsPerTile();
    const uint number = (group % perTile) * 64u + thread;
    RadiosityRay ray;
    ray.inside = number < side * side;
    ray.tileIndex = group / perTile;
    ray.cellInBlock = uint2(number % side, number / side);
    return ray;
}

// 타일의 광선 블록이 광선 atlas에서 있는 왼쪽 위다.
uint2 RadiosityRayCorner(RadiosityTile tile) {
    return (tile.atlasTexel >> RadiaRadiosityRoot.radiosityLayout.x) * RadiaRadiosityRoot.radiosityLayout.y;
}
