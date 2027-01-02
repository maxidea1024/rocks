#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Renderer/PolyteSettings.h>

// Polyte culling의 목록 용량과, GPU가 센 값이다(Docs/Design/Polyte 5.4.4절). culling의 목록은 작게
// 시작해 넘치면 자란다. 변위의 목록은 처음부터 설정의 상한이다.
namespace rocks::render {

// 목록의 항목 수다. material은 머티리얼 래스터의 목록(5.7.2절), patches와 microTriangles는 변위의
// 목록(9.4절)이다.
struct PolyteCullCapacity {
    uint32 nodes = 2u << 20;
    uint32 clusters = 4u << 20;
    uint32 visible = 2u << 20;
    uint32 material = 2u << 20;
    uint32 patches = 1u << 17;
    uint32 microTriangles = 1u << 21;

    bool operator==(const PolyteCullCapacity&) const noexcept = default;
};

// 한 프레임의 값이다. 목록의 수(nodes, clusters, visible, materialClusters, patches,
// microTriangles)는 넣으려 한 수라 용량을 넘을 수 있다.
struct PolyteCullCounters {
    // 뿌리 노드를 넣은 인스턴스와, 그 가운데 Main에서 가려져 다시 본 인스턴스 수다.
    uint32 instances = 0;
    uint32 postInstances = 0;
    uint32 nodes = 0;
    uint32 clusters = 0;
    uint32 visible = 0;
    uint32 softwareClusters = 0;
    uint32 hardwareClusters = 0;
    uint32 materialClusters = 0;
    // 변위를 나눈 pass 하나에서 가장 많았던 patch와 작은 삼각형의 수다.
    uint32 patches = 0;
    uint32 microTriangles = 0;
    // hardwareClusters 가운데 voxel cluster의 수다.
    uint32 hardwareVoxels = 0;
    // 보이는 voxel cluster(소프트웨어와 하드웨어)와 그 brick의 수다.
    uint32 voxelClusters = 0;
    uint32 bricks = 0;
    // 보이는 cluster에 든 삼각형 수다. voxel cluster는 세지 않는다.
    uint32 softwareTriangles = 0;
    uint32 hardwareTriangles = 0;
    // 가상 그림자에서 막는 물체에 가려져 버린 (인스턴스, 맵, mip), 노드, cluster의 수다. 버린 것의
    // 아래는 세지 않는다. 다른 view에서는 0이다.
    uint32 hiddenInstances = 0;
    uint32 hiddenNodes = 0;
    uint32 hiddenClusters = 0;
    // 0이 아니면 더 성기게 다시 나눠도 들지 않아 빠진 변위 표면이 있다(9.4.1절). patches와
    // microTriangles가 용량을 넘어도 다시 나눠 들었으면 0이다.
    uint32 dicingLost = 0;
    // PolyteSettings::dicingStatistics를 켰을 때 Main이 나눈 작은 삼각형과, 그 가운데 이번 프레임의
    // HZB에 가려진 patch와 작은 삼각형, 가려지지 않았지만 픽셀의 중심을 덮지 않는 작은 삼각형의
    // 수다(9.4.3절).
    uint32 dicedTriangles = 0;
    uint32 hiddenPatches = 0;
    uint32 hiddenMicroTriangles = 0;
    uint32 emptyMicroTriangles = 0;
    // 가려졌든 아니든 patch 안에서 넓이가 0인 작은 삼각형과, 가장 큰 factor가 1, 2, 3–4, 5–8인
    // patch의 수다. emptyMicroTriangles에는 넓이가 0인 것이 없다.
    uint32 flatMicroTriangles = 0;
    uint32 patchSizes[4] = {};
    // compute로 그린 변위 표면의 수다(13.4절, pass 하나에서 가장 많았던 수): 대기열에 넣으려 한
    // patch, 완성한 patch, 바로 그린 작은 삼각형, 너무 커서 픽셀을 잃은 작은 삼각형, 여섯 번
    // 나눠도 커서 버린 patch다. 앞의 patches와 microTriangles는 하드웨어로 그릴 때만 있다.
    uint32 queuedPatches = 0;
    uint32 finishedPatches = 0;
    uint32 immediateTriangles = 0;
    uint32 droppedTriangles = 0;
    uint32 unfinishedPatches = 0;
};

// 판의 texel 수(RGBA8 — uint 하나가 texel 하나)와 byte 수, 형식이다. 셰이더는
// /Engine/Private/Polyte/PolyteCullCounters.rsf다.
inline constexpr uint32 PolyteCullCountersWidth = 42;
inline constexpr usize PolyteCullCountersBytes = PolyteCullCountersWidth * 4;
inline constexpr graphics::PixelFormat PolyteCullCountersFormat = graphics::PixelFormat::RGBA8Unorm;

// 판 byte(PolyteCullCountersBytes 이상, 작은 끝)를 읽는다.
ROCKS_RENDERER_API PolyteCullCounters DecodePolyteCullCounters(Span<const uint8> bytes) noexcept;

// 넘친 목록을 담길 때까지 두 배씩 늘린 용량이다. settings의 상한에서 멈춘다. 변위 표면을 나눈
// 목록(patch, 작은 삼각형)은 센 수와 상관없이 상한이다. overflow는 상한에서도 담기지 않는 culling
// 목록이 있는가이고, dicingOverflow는 다시 나눠도 빠진
// 변위 표면이 있는가다.
struct PolyteCullGrowth {
    PolyteCullCapacity capacity;
    bool overflow = false;
    bool dicingOverflow = false;
};

// 사용 예:
//   const PolyteCullGrowth next = GrowPolyteCullCapacity(capacity, counters, settings);
//   capacity = next.capacity;
ROCKS_RENDERER_API PolyteCullGrowth GrowPolyteCullCapacity(const PolyteCullCapacity& capacity,
                                                           const PolyteCullCounters& counters,
                                                           const PolyteSettings& settings) noexcept;

} // namespace rocks::render
