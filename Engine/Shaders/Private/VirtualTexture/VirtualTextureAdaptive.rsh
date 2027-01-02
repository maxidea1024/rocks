// 칸으로 나눈 페이지 테이블의 가상 텍스처를 읽는 함수다(Docs/Design/VirtualTexture 11.4절 — UE VirtualTextureCommon.ush의
// adaptive 페이지 테이블). 자리를 (level 0의 페이지, 그 안의 자리)로 센다. 한 축이 페이지 2^20개일 때 float의 UV 하나로는
// 페이지를 가를 수 없고, 가장자리를 넘은 좌표는 옆 칸의 값을 읽기 때문이다.
//
// 사용 예:
//   const AdaptiveVirtualTexturePosition position = MakeAdaptiveVirtualTexturePosition(lookup, uv, false);
//   const AdaptiveVirtualTexturePlace place = FindAdaptiveVirtualTexturePlace(pageTable, lookup, position.page, level);
//   const VirtualTexturePageSample page = LoadAdaptiveVirtualTexturePage(pageTable, lookup, position, place, dxUv, dyUv);
#pragma once

#include "/Engine/Private/VirtualTexture/VirtualTextureCommon.rsh"

struct AdaptiveVirtualTexturePosition {
    // level 0의 페이지와 그 안의 자리([0, 1))다.
    uint2 page;
    float2 offset;
};

// 페이지 테이블에서 읽을 자리다.
struct AdaptiveVirtualTexturePlace {
    uint2 texel;
    uint mip;
    // 칸이 작아서 원한 level보다 거칠게 읽은 만큼이다.
    uint missing;
};

// 축 하나의 자리다. 좌표는 high + low이고 count는 2의 거듭제곱이다. 그래서 곱이 정확하다.
void PlaceOnAdaptiveVirtualTextureAxis(float high, float low, float count, float halfTexel, bool wraps, out uint page,
                                       out float offset) {
    precise const float scaled = high * count;
    precise const float whole = floor(scaled);
    precise const float rest = (scaled - whole) + low * count;
    precise const float carry = floor(rest);
    offset = min(rest - carry, VirtualTextureBelowOne);
    const int last = int(count) - 1;
    if (wraps) {
        precise const float turns = floor(whole / count);
        page = uint((int(whole - turns * count) + int(carry)) & last);
    } else {
        // 낮은 쪽이 여러 페이지일 수 있으므로 더한 뒤에 자른다. 2^24를 넘으면 반올림되지만 범위 밖에 남는다.
        precise const float total = whole + carry;
        const int unclamped = int(clamp(total, -1.0, count));
        const int inside = clamp(unclamped, 0, last);
        offset = unclamped < 0 ? 0.0 : (unclamped > last ? 1.0 : offset);
        // 가장자리에서 반 texel 안으로 자른다.
        offset = inside == 0 ? max(offset, halfTexel) : offset;
        offset = inside == last ? min(offset, 1.0 - halfTexel) : offset;
        page = uint(inside);
    }
}

// uv는 (높은 쪽 둘, 낮은 쪽 둘)이고 둘의 합이 좌표다.
AdaptiveVirtualTexturePosition MakeAdaptiveVirtualTexturePosition(VirtualTextureLookup lookup, float4 uv, bool wraps) {
    AdaptiveVirtualTexturePosition position;
    const float halfTexel = 0.5 / lookup.tileSize;
    PlaceOnAdaptiveVirtualTextureAxis(uv.x, uv.z, lookup.pages.x, halfTexel, wraps, position.page.x, position.offset.x);
    PlaceOnAdaptiveVirtualTextureAxis(uv.y, uv.w, lookup.pages.y, halfTexel, wraps, position.page.y, position.offset.y);
    return position;
}

// level을 읽을 테이블의 자리다. page는 level 0의 것이다. cellLevels가 0이면 칸이 없고 보통의 자리와 같다.
AdaptiveVirtualTexturePlace FindAdaptiveVirtualTexturePlace(Texture2D<uint> pageTable, VirtualTextureLookup lookup,
                                                            uint2 page, uint level) {
    // 거친 쪽은 (0, 0)에 있다.
    const uint cellLevels = lookup.cellLevels;
    const uint coarseLevel = max(level, cellLevels);
    AdaptiveVirtualTexturePlace place;
    place.texel = page >> coarseLevel;
    place.mip = coarseLevel - cellLevels;
    place.missing = coarseLevel - level;
    if (level < cellLevels) {
        // 칸마다의 간접 값이 거친 쪽의 오른쪽에 있다.
        const uint gridSide = uint(max(lookup.pages.x, lookup.pages.y)) >> cellLevels;
        const uint2 cell = page >> cellLevels;
        const uint value = pageTable.Load(int3(int(gridSide + cell.x), int(cell.y), 0));
        if (value != 0u) {
            const uint2 origin =
                uint2(value, value >> VirtualTextureCellCoordinateBits) & VirtualTextureCellCoordinateMask;
            const uint finestLevel = cellLevels - ((value >> VirtualTextureCellSizeShift) & VirtualTextureCellSizeMask);
            const uint readLevel = max(level, finestLevel);
            place.mip = readLevel - finestLevel;
            // 먼저 밀고 mask를 씌운다. FXC는 (x & ((1 << n) - 1)) >> m의 n이 변수이면 mask를 m만큼 넓게 잡는다.
            const uint blockMask = (1u << (cellLevels - readLevel)) - 1u;
            place.texel = (origin >> place.mip) + ((page >> readLevel) & blockMask);
            place.missing = readLevel - level;
        }
    }

    return place;
}

// 피드백에 적는 요청이다. 좌표는 테이블의 것이고, 모자란 만큼은 mip에서 뺀다(3.1절).
uint AdaptiveVirtualTextureRequestAt(VirtualTextureLookup lookup, AdaptiveVirtualTexturePlace place) {
    const uint level =
        place.mip + VirtualTextureRequestLevelBias - min(place.missing, VirtualTextureRequestLevelBias);
    return place.texel.x | (place.texel.y << VirtualTextureRequestCoordinateBits) |
           (level << VirtualTextureRequestLevelShift) | (lookup.space << VirtualTextureRequestSpaceShift);
}

VirtualTexturePageSample LoadAdaptiveVirtualTexturePage(Texture2D<uint> pageTable, VirtualTextureLookup lookup,
                                                        AdaptiveVirtualTexturePosition position,
                                                        AdaptiveVirtualTexturePlace place, float2 dxUv, float2 dyUv) {
    const uint entry = pageTable.Load(int3(int2(place.texel), int(place.mip)));
    const uint level = VirtualTextureEntryLevel(entry);
    const float2 inside = float2(position.page & ((1u << level) - 1u));
    const float2 offset = min((inside + position.offset) / float(1u << level), VirtualTextureBelowOne);
    return MakeVirtualTexturePageSample(lookup, entry, offset, dxUv, dyUv);
}
