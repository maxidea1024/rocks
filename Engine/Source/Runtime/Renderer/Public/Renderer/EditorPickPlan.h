#pragma once

#include <Base/Types.h>
#include <RenderData/EditorPicking.h>
#include <Renderer/RenderView.h>

// 렌더러의 편집 picking 판정과 선택 코드다(Docs/Design/Renderer 49.4·49.5절 SP-RN2). Renderer가
// packet 요청을 판정하고(EditorPickPlan), RendererGpu가 Ok 요청마다 hit proxy·모음 pass를, 거부
// 요청마다 머리만 쓴 결과 텍스처를 만든다.
namespace rocks::render {

// 이번 프레임 picking 요청 하나의 판정이다(packet 요청 순 — Renderer::EditorPicks).
struct EditorPickPlan {
    EditorPickRequest request;
    EditorPickStatus status = EditorPickStatus::Rejected;
    // 판정 view의 결과 번호(Renderer::Views() 안 — Ok일 때만 뜻이 있다)다.
    uint32 viewResult = 0;
    // 자른 영역(Ok일 때만)이다.
    EditorPickRegion region;
    // 그 view를 만났는가다(packet view를 다 돈 뒤 거짓이면 view가 없거나 그리지 않았다 — 거부).
    bool resolved = false;
};

// view 출력 크기다(outputSize가 0이면 render 크기 — 49.4절 좌표 기준).
inline IntVec2 EditorPickOutputSize(const RenderView& view) noexcept {
    return view.outputSize.x > 0 && view.outputSize.y > 0 ? view.outputSize : view.renderSize;
}

// 결과 항목 용량이다: 점은 영역 픽셀 수, 사각형은 min(영역 픽셀 수, GPU Scene 행 수 + 편집 요소 id
// 최대)(중복 없는 행·요소 집합이라 넘치지 않는다 — 49.8절 SP-RN2c 가상 행), 거부는 0이다.
inline uint32 EditorPickCapacity(const EditorPickPlan& plan, uint32 gpuRows,
                                 uint32 elementIds) noexcept {
    if (plan.status != EditorPickStatus::Ok) {
        return 0;
    }

    const uint64 pixels =
        static_cast<uint64>(plan.region.size.x) * static_cast<uint64>(plan.region.size.y);
    if (plan.request.kind == EditorPickKind::Point) {
        return static_cast<uint32>(pixels);
    }

    const uint64 rows = static_cast<uint64>(gpuRows) + elementIds;
    return static_cast<uint32>(pixels < rows ? pixels : rows);
}

// 선택 코드(8 bit — UE EditorSelection stencil 식, HLSL EditorPickCommon.rsh EditorSelectionCode와
// 같다)다: 하위 선택은 색 1·고유 id 번호 mod 32, 선택은 색 0·고유 id 번호 mod 28 + 4, 둘 다 아니면
// 0이다. 둘 다면 하위 선택이다. outline은 외곽선 묶음 번호(RenderInstanceEditorOutlineMask 비트)다.
// 시험·진단용이다 — GPU는 셰이더가 같은 식으로 쓴다.
ROCKS_RENDERER_API uint32 EditorSelectionCode(uint32 outline, bool selected, bool subdued) noexcept;

} // namespace rocks::render
