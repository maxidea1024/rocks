#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Polyte culling의 CPU 기준이다(Docs/Design/Polyte 5.3절·7.2절 — 셰이더는 Polyte/Polyte*Cull.rsf).
// 배정밀도로 계산하고, 반올림으로 답이 갈릴 수 있는 자리는 Maybe로 돌려준다. 시험과 진단에만
// 쓴다.
namespace rocks::render {

// 차례가 뜻을 갖는다: 둘 다 = 작은 쪽, 하나라도 = 큰 쪽이다.
enum class PolyteCullAnswer : uint8 {
    No,
    Maybe,
    Yes
};

// GPU 표의 CPU 사본이다(PolytePageStreaming의 배열과, 올린 page를 자리에 놓은 것).
struct PolyteCullTables {
    Span<const uint32> pages;
    Span<const uint32> hierarchy;
    Span<const shader::ShaderUint4> meshes;
    Span<const uint32> leaves;
    // 조립 메시의 붙임 표다. 조립 메시가 없으면 비워도 된다.
    Span<const shader::ShaderFloat4> attachments;
};

struct PolyteCullReferenceInputs {
    PolyteCullTables tables;
    // GPU Scene 항목이다(행마다 GpuSceneInstanceFloat4Count개).
    Span<const shader::ShaderFloat4> scene;
    // skin 자료(SkinRecords.h)다. 스킨 메시가 없으면 비워도 된다.
    Span<const shader::ShaderFloat4> skin;
    // 인스턴스 묶음의 값이다(묶음마다 InstanceGroupFloat4Count개). 묶음의 인스턴스가 없으면 비어도
    // 된다.
    Span<const shader::ShaderFloat4> instanceGroups;
    // 스플라인 메시의 값이다(Shared/SplineMeshLayout.h). 휘는 행이 없으면 비어도 된다.
    Span<const shader::ShaderFloat4> instanceCustomData;
    Span<const PolyteCullCandidate> candidates;
    Span<const PolyteCullView> views;
    PolyteSettings settings;
    // 화면 전체를 덮는 가림의 device 깊이(reversed-Z)다. 0이면 아무것도 가리지 않는다.
    float occluderDepth = 0.0f;
    // 비교하는 두 값의 상대 차이와 화면 픽셀이 이 안이면 Maybe다. 0이면 답은 늘 No나 Yes다.
    double relativeTolerance = 0.0;
    double pixelTolerance = 0.0;
};

// 고른 cluster 하나다.
struct PolyteCullChoice {
    // 후보의 행(플래그 포함)과 view, cluster 자리(PolytePlaceUnitShift)다.
    uint32 row = 0;
    uint32 view = 0;
    uint32 cluster = 0;
    // 붙임 번호 + 1이다. 조립 메시의 부품에 속하지 않으면 0이다. 같은 cluster를 붙임마다 고른다.
    uint32 attachment = 0;
    // Maybe면 셰이더가 골라도, 고르지 않아도 맞다.
    PolyteCullAnswer chosen = PolyteCullAnswer::No;
    // 하드웨어 래스터로 그리는가다.
    PolyteCullAnswer hardware = PolyteCullAnswer::No;
};

// 후보마다 계층을 내려가 고를 cluster를 out 끝에 더한다. 답이 No인 것은 더하지 않는다. 오류: 표의
// 번호가 범위를 벗어나면 CorruptData, 할당 실패.
//
// 사용 예:
//   Array<PolyteCullChoice> expected(allocator);
//   auto selected = SelectPolyteClusters(inputs, expected);
ROCKS_RENDERER_API Result<void> SelectPolyteClusters(const PolyteCullReferenceInputs& inputs,
                                                     Array<PolyteCullChoice>& out) noexcept;

// 같은 화면이 요청하는 page를 요청 번호마다 answers에 적는다(4.2절). answers는 요청 번호의
// 수(PolytePageStreaming::RequestCount)만큼이고 No로 채워 준다. 오류: SelectPolyteClusters와 같다.
ROCKS_RENDERER_API Result<void> SelectPolytePageRequests(const PolyteCullReferenceInputs& inputs,
                                                         Array<PolyteCullAnswer>& answers) noexcept;

} // namespace rocks::render
