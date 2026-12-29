#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::streaming {

// 스트리밍 텍스처 하나가 가질 수 있는 mip 수의 상한이다(한 변 32,768 texel).
inline constexpr uint32 MaxStreamingMips = 16;

// 텍스처 크기 계수의 기본값이다(UE의 새 거리 식이 쓰는 0.71). 거리를 bounds 표면까지 정확히 재면
// 필요한 크기가 조금 크게 나온다. 예를 들어 513 texel이 필요하다고 나와 1024 mip을 올리는 일을
// 막는다.
inline constexpr float DefaultStreamingAssetScale = 0.71f;

// 상주 계획이 보는 텍스처 하나의 값이다(Docs/Design/TextureStreaming 4.3·4.10절).
//
// 여기서 "mip 수 M"은 가장 작은 mip부터 M개가 상주한다는 뜻이다. 예를 들어 1024×1024 텍스처의 mip은
// 11개이고, mip 수 11이면 1024까지, 10이면 512까지 상주한다.
//
// 보통은 에셋에서 만든다(StreamingTextureFromAsset.h의 MakeStreamingTextureDesc). 직접 채운 값은
// ValidateStreamingTextureDesc가 확인하며, ResidencyPlanner::AddTexture도 같은 검사를 한다.
struct StreamingTextureDesc {
    // 텍스처 내용의 판이다. 값이 바뀌면 전에 보고한 전송 실패를 잊고 다시 시도한다.
    uint64 revision = 0;

    // 쿠킹된 mip 수(N)와, 늘 상주하는 가장 작은 mip의 수다. 상주 꼬리는 1 이상 N 이하다.
    uint32 mipCount = 0;
    uint32 residentTailMips = 1;

    // 위쪽 mip 가운데 선택 payload에 든 것의 수(O)와, 그 payload를 지금 읽을 수 있는지다. 읽을 수
    // 없거나 필수 mip(N − O개)이 아직 다 상주하지 않았으면 N − O까지만 요구한다.
    uint32 optionalMips = 0;
    bool optionalMipsAvailable = false;

    // 스트리밍할 mip 수다. 0 이하이면 상주 꼬리를 뺀 전부다. 예를 들어 N = 11, 값이 3이면 mip 수는
    // 8 아래로 내려가지 않는다.
    int32 streamedMips = -1;

    // 최대 mip 수를 줄이는 값이다. 적힌 차례로 적용한다. cinematicMips는 시네마틱에서만 쓰는 위쪽
    // mip의 수이고, forceResident와 useCinematicMips를 함께 켠 텍스처에서는 빼지 않는다. mipBias는
    // 메모리 등급이 빼는 수, groupMaxMips는 그룹의 최대 크기에서 나온 상한(0이면 없음)이다
    // (TextureGroupLimits.h의 TextureMipLimit). globalMipBias는 모든 텍스처에서 빼는 전역 설정이다.
    uint32 cinematicMips = 0;
    bool useCinematicMips = false;
    uint32 mipBias = 0;
    uint32 groupMaxMips = 0;
    uint32 globalMipBias = 0;

    // 화면에서 잰 요구 크기에 곱하는 계수다. 0보다 큰 유한 값이어야 한다.
    float assetScale = DefaultStreamingAssetScale;

    // 모든 mip을 요구한다(전역 강제 상주 설정과 Skybox 그룹). 보이는 mip부터 나눠 올리는 것은
    // TS4다(Docs/Design/TextureStreaming 4장).
    bool forceResident = false;
    // 지형 height·weight 맵이다. 숨은 축소를 하지 않고, 예산이 모자라도 깎지 않는다.
    bool terrain = false;
    // 멀리 있는 물체를 합친 텍스처다(HierarchicalLOD 그룹). 예산이 모자라도 깎지 않는다.
    bool hierarchicalLod = false;
    // 먼저 올리고 늦게 깎는다(그룹 HighPriorityLoad).
    bool highPriority = false;
    // 어디에 쓰이는지 모르는 사용자가 있다(데칼, 후처리). 늘 보이는 것으로 치고 모든 mip을
    // 요구한다. 올리고 깎는 순서는 화면에 보이는 보통 텍스처와 같다. 이런 사용자가 없고 사용 기록도
    // 없는 텍스처는 아무도 쓰지 않는 것이므로 꼬리만 남긴다.
    bool usedAnywhere = false;
    // 라이트맵과 섀도맵이다. 크기가 커도 "아주 큰 텍스처"의 불이익을 받지 않는다.
    bool lightmap = false;

    // 우선순위가 같은 텍스처의 순서를 정하는 값이다. 큰 것이 먼저 올라가고 나중에 깎인다. 텍스처의
    // 정체성에서 만들면 등록한 순서와 상관없이 결과가 같다.
    uint64 tieBreaker = 0;

    // mip 수마다의 메모리 크기다. mipBytes[M − 1]은 가장 작은 mip부터 M개를 합친 바이트다. 앞의
    // mipCount개만 읽으며, 0보다 크고 앞의 값보다 작지 않아야 한다. 장치가 할당 단위로 올린 값을
    // 넣으면 이웃한 값이 같을 수 있다. 계획은 바이트가 줄지 않는 mip만 깎지는 않는다.
    uint64 mipBytes[MaxStreamingMips] = {};

    // mip 수 M이 차지하는 바이트다. M은 mipCount 이하여야 하고 0이면 0이다.
    constexpr uint64 BytesFor(uint32 mips) const noexcept {
        return mips == 0 ? 0 : mipBytes[mips - 1];
    }

    // 긴 변이 size texel 이상이 되는 가장 작은 mip 수다. 상주 꼬리와 mipCount 사이로 자른다. 위의
    // 줄이는 값은 보지 않는다. 예: mip이 11개이면 512 → 10, 513 → 11, 4096 → 11.
    ROCKS_TEXTURESTREAMING_API uint32 MipsForSize(double size) const noexcept;
};

// desc가 위 규칙을 지키는지 본다. 어긴 것이 있으면 InvalidArgument다.
ROCKS_TEXTURESTREAMING_API Result<void>
ValidateStreamingTextureDesc(const StreamingTextureDesc& desc) noexcept;

} // namespace rocks::streaming
