#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/GraphPassAccesses.h>

namespace rocks::render {

struct PolyteListOutput;
struct SceneGpuFrame;

namespace polyte_bins {
struct Draw;
} // namespace polyte_bins

// 깊이를 머티리얼이 정하는 섹션(WPO, 마스크, 변위)을 가상 그림자의 풀에 그릴 때, 머티리얼의
// 셰이더와 자원을 주는 쪽이다(Docs/Design/VirtualShadows 5.6절). 머티리얼을 아는 렌더러가 구현하고
// PolyteVirtualShadowGpu가 부른다.
//
// 사용 예(구현하는 쪽):
//   Result<Span<const polyte_bins::Draw>> RecordDraws(...) noexcept override {
//       // bin마다 PolyteShadowMaterial 셰이더의 파이프라인을 state로 만들고 줄을 정한다.
//       polyte_bins::UseListRow(draw, lists.RowOf(0, binColumns[bin.number]));
//   }
class PolyteVirtualShadowMaterials {
public:
    // 그리기 pass마다 한 번 부른다. 머티리얼 텍스처의 읽기를 accesses에 선언하고, 그래프 arena에 둔
    // 그리기를 준다. 준비되지 않은 머티리얼은 뺀다. state는 대상이 없는 pass의 것이고 정점·픽셀
    // 셰이더만 채우면 된다. 오류: 할당·그래프 오류.
    virtual Result<Span<const polyte_bins::Draw>>
    RecordDraws(const SceneGpuFrame& frame, const graphics::PipelineDesc& state,
                const PolyteListOutput& lists, GraphPassAccesses& accesses) noexcept = 0;

protected:
    ~PolyteVirtualShadowMaterials() = default;
};

} // namespace rocks::render
