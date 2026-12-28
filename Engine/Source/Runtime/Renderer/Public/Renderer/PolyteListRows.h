#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderCustomDepth.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class PolyteRowSource;
class RenderScene;

// 장면 view의 카메라로 그리지만 표면은 아닌 pass다(Docs/Design/Polyte 5.8.3절).
enum class PolyteListUse : uint8 {
    CustomDepth,
    HitProxy,
    EditorSelection
};

// culling의 view 번호 하나다. 번호는 PolyteListRows::views 안의 자리다.
struct PolyteListView {
    PolyteListUse use = PolyteListUse::CustomDepth;
    // CustomDepth의 스텐실이다. 값과 mask가 다른 물체는 view 번호가 다르다.
    uint8 stencilValue = 0;
    RenderStencilMask stencilMask = RenderStencilMask::Default;
    // PolyteListRows::bins 안의 범위다.
    uint32 binOffset = 0;
    uint32 binCount = 0;
};

// 장면 view 하나가 Polyte로 그리는 custom depth, 집기, 선택이다.
struct PolyteListRows {
    explicit PolyteListRows(Allocator& allocator) noexcept
        : candidates(allocator), views(allocator), bins(allocator) {
    }

    void Clear() noexcept {
        candidates.Clear();
        views.Clear();
        bins.Clear();
    }

    bool Has(PolyteListUse use) const noexcept {
        for (const PolyteListView& view : views) {
            if (view.use == use) {
                return true;
            }
        }

        return false;
    }

    Span<const PolyteShadingBin> BinsOf(const PolyteListView& view) const noexcept {
        return bins.View().Slice(view.binOffset, view.binCount);
    }

    // view 번호는 views의 자리다.
    Array<PolyteCullCandidate> candidates;
    Array<PolyteListView> views;
    // view마다 번호 오름차순이다.
    Array<PolyteShadingBin> bins;
};

// rows에서 use를 Polyte로 그리는 행을 out에 더하고, 나머지를 meshRows에 차례대로 적는다(앞의 것은
// 지운다). 인스턴스 묶음은 그리는 인스턴스마다 후보 하나다. CustomDepth는 custom depth를 켠 행만
// 더하고, HitProxy는 RenderInstanceEditorUnpickable인 행을 양쪽 모두에서 뺀다. 오류: 할당 실패.
//
// 사용 예:
//   const PolyteRowSource source(scene, gpuScene, meshes, rendererPolyte);
//   (void)AppendPolyteListRows(source, scene, DrawRows(visibleRows, &visibleInstances),
//                              PolyteListUse::HitProxy, meshRows, result.polyteLists);
//   ... meshRows는 보통 메시의 묶음으로 만든다 ...
ROCKS_RENDERER_API Result<void> AppendPolyteListRows(const PolyteRowSource& source,
                                                     const RenderScene& scene, const DrawRows& rows,
                                                     PolyteListUse use, Array<uint32>& meshRows,
                                                     PolyteListRows& out) noexcept;

} // namespace rocks::render
