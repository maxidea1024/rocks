#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullView.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Polyte 래스터의 CPU 기준이다(Docs/Design/Polyte 5.5절·7.2절 — 셰이더는 Polyte/PolyteRaster*.rsf).
// 배정밀도로 계산한다. voxel cluster의 brick도 같은 방식으로 그리고 견준다(10.6.3절). 시험과
// 진단에만 쓴다.
namespace rocks::render {

// GPU 버퍼의 CPU 사본이다.
struct PolyteRasterReferenceInputs {
    // page 버퍼 전체와, 한 메시가 쓰는 섹션 수와 본 수의 상한이다.
    Span<const uint32> pages;
    uint32 sectionCount = 1;
    uint32 boneCount = 0;
    // page에 조립 메시의 것이 있을 수 있다(PolytePageView::Open의 assembly).
    bool assembly = false;
    // GPU Scene 항목(행마다 GpuSceneInstanceFloat4Count개)이다.
    Span<const shader::ShaderFloat4> scene;
    // skin 자료(SkinRecords.h)다. 스킨 메시가 없으면 비워도 된다.
    Span<const shader::ShaderFloat4> skin;
    // 조립 메시의 붙임 표다. 조립 메시가 없으면 비워도 된다.
    Span<const shader::ShaderFloat4> attachments;
    // 스플라인 메시의 값이다(Shared/SplineMeshLayout.h). 휘는 행이 없으면 비어도 된다.
    Span<const shader::ShaderFloat4> instanceCustomData;
    // 섹션 상태 표다.
    Span<const uint32> sections;
    const PolyteCullView* view = nullptr;
    // 보이는 cluster 목록 전체(용량 × PolyteItemWords)와 양 끝에 적힌 수다.
    Span<const uint32> visible;
    uint32 softwareClusters = 0;
    uint32 hardwareClusters = 0;
};

// 기준과 다른 픽셀의 수다.
struct PolyteRasterMismatch {
    // 무엇인가가 그려진 픽셀이다.
    uint32 covered = 0;
    // covered 가운데 voxel cluster의 brick을 가리키는 픽셀이다.
    uint32 voxels = 0;
    // 가리키는 삼각형이나 brick이 없거나, 그 픽셀을 덮지 않거나, 버려야 할 삼각형이다.
    uint32 wrongSurface = 0;
    // 삼각형이나 brick은 맞지만 깊이가 다르다.
    uint32 wrongDepth = 0;
    // 더 앞에 있는 삼각형이나 voxel을 놓쳤다.
    uint32 missing = 0;

    bool IsMatch() const noexcept {
        return covered != 0 && wrongSurface == 0 && wrongDepth == 0 && missing == 0;
    }
};

// 픽셀 중심을 덮는 가장 앞의 삼각형이나 voxel을 out(view 크기의 행 차례)에 적는다. 부호화는
// Shared/PolyteVisibilityLayout.h다. 오류: 크기가 다르면 InvalidArgument, 표의 번호가 범위를
// 벗어나거나 page가 깨졌으면 CorruptData, 할당 실패.
ROCKS_RENDERER_API Result<void> DrawPolyteReference(const PolyteRasterReferenceInputs& inputs,
                                                    Allocator& allocator,
                                                    Span<uint64> out) noexcept;

// 다른 방식으로 그린 pixels를 본다. 정점을 1/256 픽셀로 반올림해 갈릴 수 있는 가장자리는 둘 다
// 맞다고 본다. 오류는 위와 같다.
//
// 사용 예:
//   auto mismatch = ComparePolyteRaster(inputs, allocator, pixels);
//   ok = mismatch && mismatch.Value().IsMatch();
ROCKS_RENDERER_API Result<PolyteRasterMismatch>
ComparePolyteRaster(const PolyteRasterReferenceInputs& inputs, Allocator& allocator,
                    Span<const uint64> pixels) noexcept;

} // namespace rocks::render
