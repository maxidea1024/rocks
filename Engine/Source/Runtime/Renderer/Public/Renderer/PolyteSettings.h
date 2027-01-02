#pragma once

#include <Base/Types.h>

namespace rocks::render {

// Polyte의 렌더러 설정이다(Docs/Design/Polyte — CVar render.polyte.*).
struct PolyteSettings {
    // 거짓이면 Polyte가 있는 메시도 대체 메시로 그린다(UE r.Nanite).
    bool enabled = true;
    // 거짓이면 Masked 머티리얼을 쓰는 인스턴스는 대체 메시로 그린다(UE
    // r.Nanite.AllowMaskedMaterials).
    bool allowMasked = true;
    // 거짓이면 스킨 메시는 Polyte 데이터가 있어도 보통 메시로 그린다(8장, UE
    // r.Nanite.AllowSkinnedMeshes).
    bool allowSkinned = true;
    // 거짓이면 Polyte로 그릴 때도 원래 머티리얼을 쓴다(12장, UE r.Nanite.MaterialOverrides).
    bool materialOverrides = true;
    // 스트리밍 page가 쓰는 GPU 메모리(MiB)다. 루트 page는 여기에 넣지 않는다(UE
    // r.Nanite.Streaming.StreamingPoolSize).
    uint32 streamingPoolMb = 512;
    // 참이면 화면이 요청하지 않은 page까지 모두 올린다(진단과 시험).
    bool loadAllPages = false;
    // 자리가 모자라 낮춘 화질(1.0–0.3)이다. RendererPolyte가 채운다: 아래 maxPixelsPerEdge를 이
    // 값으로 나눈 것이 실제 한계다(4.5절).
    float streamingQuality = 1.0f;
    // 모서리 하나가 이만큼의 픽셀이 되는 cluster를 고른다. 작을수록 자세하다(UE
    // r.Nanite.MaxPixelsPerEdge). Radia 카드는 이 값을 따르지 않고 늘 1이다(PolyteCardSettingsOf).
    float maxPixelsPerEdge = 1.0f;
    // 모서리가 이보다 긴 cluster는 하드웨어로 그린다(UE r.Nanite.MinPixelsPerEdgeHW).
    float minPixelsPerEdgeHardware = 32.0f;
    // 거짓이면 모든 cluster를 하드웨어로 그린다. 그림이 이상할 때 어느 래스터의 탓인지 가르고
    // 비용을 견줄 때 쓴다(UE r.Nanite.ComputeRasterization).
    bool computeRaster = true;
    // culling 목록이 자랄 수 있는 항목 수다(UE r.Nanite.MaxNodes·MaxCandidateClusters·
    // MaxVisibleClusters).
    uint32 maxNodes = 8u << 20;
    uint32 maxCandidateClusters = 16u << 20;
    uint32 maxVisibleClusters = 4u << 20;
    // 깊이를 머티리얼이 정하는 cluster의 목록이 자랄 수 있는 항목 수다. cluster 하나가 머티리얼마다
    // 한 번씩 든다.
    uint32 maxMaterialClusters = 4u << 20;
    // 거짓이면 변위 머티리얼도 밀지 않은 바탕 삼각형으로 그린다(9장, UE r.Nanite.Tessellation).
    bool tessellation = true;
    // 변위 표면을 나눈 작은 삼각형의 변이 이만큼의 픽셀이 된다(UE r.Nanite.DicingRate).
    // maxPixelsPerEdge와 곱해 쓴다.
    float dicingRate = 2.0f;
    // 나누는 중인 patch와 다 나눈 patch 목록 각각이, 그리고 작은 삼각형 목록이 갖는 항목의
    // 수다. 더 필요하면 성기게 나눈다(UE r.Nanite.MaxCandidatePatches, MaxVisiblePatches).
    uint32 maxPatches = 1u << 20;
    uint32 maxMicroTriangles = 8u << 20;
    // 나눈 삼각형 가운데 보이지 않는 몫을 센다(PolyteCullCounters::dicedTriangles). 재는 동안에만
    // 켠다. 그림은 바뀌지 않는다.
    bool dicingStatistics = false;
};

// 장치가 Polyte를 그릴 수 있는가와, page 버퍼 하나의 최대 byte다(PolyteCapsOf).
struct PolyteCaps {
    bool supported = false;
    // 쿠킹한 셰이더에 Deferred 경로가 있는가다. Polyte는 Deferred view만 그리므로(1.3절), 없으면
    // page도 올리지 않는다. 장치가 아니라 부르는 쪽이 채운다.
    bool deferredShaders = true;
    uint64 maxBufferBytes = 0;

    bool operator==(const PolyteCaps&) const noexcept = default;
};

} // namespace rocks::render
