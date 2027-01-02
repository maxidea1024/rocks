#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

#include "RayMaterialDispatch.h"

// 표면을 미는 머티리얼을 compute로 그리는 pass(Docs/Design/Polyte 13.4절)가 함께 쓰는 도구다.
// 화면의 visibility buffer와 가상 그림자의 풀에 그리는 pass가 쓴다. 하드웨어 그리기의
// PolyteBinDraws.h에 대응한다.
namespace rocks::render::polyte_bins {

// bin 하나의 간접 dispatch다(그래프 arena).
struct ComputeDraw {
    RayMaterialDispatch material;
    uint64 argumentOffset = 0;
};

// Parameters는 pass의 Polyte 자원 구조체다.
template <typename Parameters>
struct ComputePassRecord {
    Span<const ComputeDraw> draws;
    SharedConstantBindings bindings;
    const Parameters* polyte = nullptr;
    GraphBuffer arguments{};
    StringView passName{};
};

// 묶지 못한 bin은 건너뛰고 pass마다 한 번 알린다. 돌려주는 값은 건너뛴 수다.
template <typename Parameters>
uint32 Execute(GraphPassContext& pass, const ComputePassRecord<Parameters>& record) noexcept {
    uint32 failures = 0;
    for (const ComputeDraw& draw : record.draws) {
        const char* failed = BindRayMaterial(pass, record.bindings, draw.material);
        if (failed == nullptr &&
            !pass.SetParameters(*draw.material.material->passMap, record.polyte)) {
            failed = "Polyte resources";
        }

        if (failed == nullptr) {
            pass.Commands().DispatchIndirect(pass.Buffer(record.arguments), draw.argumentOffset);
        } else if (failures++ == 0) {
            Log::Error(LogRenderer,
                       "Polyte {Pass} compute raster could not bind its {What}; the displaced "
                       "surface is missing this frame",
                       record.passName, StringView(failed));
        }
    }

    return failures;
}

} // namespace rocks::render::polyte_bins
