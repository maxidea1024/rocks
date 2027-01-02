#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/SceneGpuFrame.h>

namespace rocks::render {

class ShaderSet;

// HZB를 만드는 데 읽는 것이다. 모두 이 그래프의 것이다.
struct VirtualShadowHzbInputs {
    // 맵 자료(raw)다.
    GraphBufferView maps;
    GraphBuffer records;
    GraphTexture depths;
    // 이 화면에서 더 부르지 않는다. 지난 HZB가 남은 페이지 가운데 다시 그리지 않은 것의 표시를
    // 끈다(11.2절).
    bool last = false;
};

// 막는 물체로 그림자의 물체를 거르는 데 쓰는 HZB다(Docs/Design/VirtualShadows 11장). 풀의
// 페이지마다 가장 먼 깊이의 mip 다섯을 갖는 텍스처 하나다. 어느 페이지의 것을 믿어도 되는지는
// 페이지 기록의 VirtualShadowHzb* bit가 정한다. 규칙의 CPU 기준은 VirtualShadowPageReference와
// VirtualShadowHzbReference다.
//
// 사용 예(렌더 lane, VirtualShadowPagesGpu가 갖는다):
//   auto begun = hzb.BeginFrame(frame, poolPages, wanted);
//   ... hzb.IsNew()이면 이 프레임의 첫 실행이 모든 페이지의 bit를 끈다 ...
//   auto built = hzb.Build(frame, inputs);          // Polyte를 그린 뒤마다
//
// 스레드: 렌더 lane 전용이다.
class VirtualShadowHzbGpu {
public:
    ROCKS_RENDERER_API explicit VirtualShadowHzbGpu(Allocator& allocator) noexcept;
    VirtualShadowHzbGpu(const VirtualShadowHzbGpu&) = delete;
    VirtualShadowHzbGpu& operator=(const VirtualShadowHzbGpu&) = delete;

    // 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound다.
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders) noexcept;

    // 이 그래프에서 쓸 텍스처를 준비한다. wanted가 거짓이면 놓는다. 만든 텍스처가 장치에 생기지
    // 못했으면(메모리 부족) Warning을 한 번 내고, wanted를 끄거나 풀의 크기를 바꿀 때까지 없이
    // 지낸다. 그림은 같고 느릴 뿐이다. 오류: 열지 않았거나 페이지가 없으면 InvalidArgument, 그
    // 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> BeginFrame(const SceneGpuFrame& frame, uint32 poolPages,
                                               bool wanted) noexcept;

    // 이 그래프에 텍스처가 있는가다. 없으면 Build를 부르지 않는다.
    bool IsReady() const noexcept {
        return !texture_.IsNull();
    }

    // 이 그래프에서 막 만들었다. 내용이 정해지지 않았으므로 어느 페이지의 것도 믿으면 안 된다.
    bool IsNew() const noexcept {
        return new_;
    }

    // 셰이더가 읽는 view(모든 mip)다. 없으면 null이다.
    GraphTextureView View() const noexcept {
        return view_;
    }

    // HZB를 만든 뒤 Polyte가 그린 페이지를 골라 다시 만든다. 오류: 텍스처가 없거나 입력이 비면
    // InvalidArgument, 그 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> Build(const SceneGpuFrame& frame,
                                          const VirtualShadowHzbInputs& inputs) const noexcept;

    // 프레임 사이에 남는 텍스처다. 없으면 null이다.
    RenderHandle Handle() const noexcept {
        return handle_;
    }

    // 텍스처를 놓는다. 다음 BeginFrame이 새로 만든다.
    ROCKS_RENDERER_API void Release(Array<RenderHandle>& retired) noexcept;

private:
    Result<void> Create(const SceneGpuFrame& frame) noexcept;

    Allocator* allocator_;
    PostShaderPass select_;
    PostShaderPass build_;
    RenderHandle handle_;
    uint32 poolPages_ = 0;
    // handle_이 한 번이라도 준비된 것을 보았는가다.
    bool seenReady_ = false;
    // 만들지 못했다.
    bool failed_ = false;
    // 이 그래프의 것이다.
    bool new_ = false;
    GraphTexture texture_;
    GraphTextureView view_;
};

} // namespace rocks::render
