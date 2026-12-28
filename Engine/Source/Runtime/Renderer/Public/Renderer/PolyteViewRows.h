#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class GpuScene;
class RenderMeshTable;
class RendererPolyte;
class RenderScene;
struct InstanceScreenSizeLimit;

// view의 보이는 행을 나눈 결과다.
struct PolyteViewRows {
    explicit PolyteViewRows(Allocator& allocator) noexcept
        : candidates(allocator), meshRows(allocator), bins(allocator) {
    }

    void Clear() noexcept {
        candidates.Clear();
        meshRows.Clear();
        bins.Clear();
        writesVelocity = false;
    }

    // Polyte로 그리는 인스턴스다(view 번호는 0).
    Array<PolyteCullCandidate> candidates;
    // 보통 메시로 그리는 행이다(장면 행 오름차순).
    Array<uint32> meshRows;
    // 후보의 섹션이 쓰는 셰이딩 bin이다(번호 오름차순, 중복 없음).
    Array<PolyteShadingBin> bins;
    // velocity를 쓰는 후보가 있는가다.
    bool writesVelocity = false;
};

struct PolyteViewRowsInputs {
    const RenderScene* scene = nullptr;
    const GpuScene* gpuScene = nullptr;
    const RenderMeshTable* meshes = nullptr;
    const RendererPolyte* polyte = nullptr;
    // 보이는 장면 행과, 묶음에서 그리는 chunk다.
    DrawRows visibleRows;
    // 이 view가 velocity를 그리는가와, 화면에서 작은 인스턴스를 빼는 한도다(null이면 빼지 않는다).
    bool velocity = false;
    const InstanceScreenSizeLimit* sizeLimit = nullptr;
};

// 보이는 행을 Polyte 후보와 보통 메시로 나눈다(Docs/Design/Polyte 5.1.1절 — view의 조건은 부르는
// 쪽이 본다). 인스턴스 묶음은 보이는 chunk의 인스턴스마다 후보 하나다. 주 pass에서 숨긴 행은 보통
// 메시 쪽에 남는다. 오류: 할당 실패.
//
// 사용 예:
//   (void)SplitPolyteRows({&scene, &gpuScene, &meshes, &polyte,
//                          DrawRows(visibleRows, &visibleInstances), true}, result.polyte);
ROCKS_RENDERER_API Result<void> SplitPolyteRows(const PolyteViewRowsInputs& inputs,
                                                PolyteViewRows& out) noexcept;

} // namespace rocks::render
