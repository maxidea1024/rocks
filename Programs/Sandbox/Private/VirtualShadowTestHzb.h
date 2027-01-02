#pragma once

#include "PolyteTestRenderer.h"

#include <Base/Types.h>
#include <Graphics/Device.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPagesGpu.h>

#if SANDBOX_POLYTE_BUILD
namespace sandbox {

// 보통 메시로 그린 막는 물체를 가상 그림자의 HZB에 넣는다(Docs/Design/VirtualShadows 11.6절).
// 엔진은 Polyte를 그린 페이지의 HZB만 만들므로, 이 pass가 이번 프레임에 그린 페이지를 모두 Polyte를
// 그린 것처럼 적는다.
//
// 사용 예(막는 물체를 그린 pass 뒤에):
//   ok = hzb.AddMarks(frame, *pages, VirtualShadowTestStage::PoolPages) &&
//        stage.Pages().BuildHzb(frame, true).IsOk();
class VirtualShadowTestHzb {
public:
    // log와 renderer는 이것보다 오래 산다.
    VirtualShadowTestHzb(PolyteTestLog& log, PolyteTestRenderer& renderer) noexcept
        : test_(log), renderer_(renderer) {
    }

    // poolPages는 풀의 페이지 수다. 실패는 log에 적는다.
    bool AddMarks(const rocks::render::SceneGpuFrame& frame,
                  const rocks::render::VirtualShadowPageBuffers& pages,
                  rocks::uint32 poolPages) noexcept;

    // 렌더러를 닫기 전에 부른다.
    void Close() noexcept;

private:
    PolyteTestLog& test_;
    PolyteTestRenderer& renderer_;
    rocks::graphics::PipelineHandle pipeline_;
};

} // namespace sandbox
#endif
