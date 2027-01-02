#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

class RenderGraph;
class RenderLaneContext;

// 요청 하나의 결과를 렌더러에 알린다. 값으로 복사해 pass의 람다에 담는다. 그래프를 실행할 때까지
// 유효하다.
struct RenderTargetPassReport {
    void* owner = nullptr;
    uint64 number = 0;
    // 대상에 그리는 명령을 장치 명령 목록에 적었다. pass가 여럿이면 pass마다 불러도 된다.
    void (*recorded)(void* owner, uint64 number) noexcept = nullptr;
    // pass를 실행하다 실패했다.
    void (*failed)(void* owner, uint64 number, ErrorCode error) noexcept = nullptr;

    void NoteRecorded() const noexcept {
        recorded(owner, number);
    }

    void Fail(ErrorCode error) const noexcept {
        failed(owner, number, error);
    }
};

// RenderTargetPasses::AddPasses가 받는 것이다. 부르는 동안만 유효하다. 값인 target과 report는
// pass의 람다에 복사해도 된다. lane은 담지 않는다.
struct RenderTargetPassContext {
    RenderGraph& graph;
    graphics::Device& device;
    RenderLaneContext& lane;
    // 그릴 대상의 mip 0이다. 2D이고 이미 그래프에 가져왔다. 앞 요청의 그림이 있으므로 Load로 연다.
    GraphTexture target;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    uint32 width = 0;
    uint32 height = 0;
    // 요청한 때의 장면 시간이다(초).
    float time = 0.0f;
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;
    RenderTargetPassReport report;
};

// render target에 그리는 pass를 장면의 그래프에 더하는 쪽이다(Docs/Design/ScreenCanvas 7장).
// RenderTargetDrawRequest::passes가 가리키고, 렌더러는 무엇을 그리는지 모른다. packet의 arena에
// 살고 소멸자는 불리지 않는다.
//
// 사용 예:
//   Result<void> AddPasses(const RenderTargetPassContext& context) const noexcept override {
//       if (!IsReady()) {
//           return Result<void>::Failure(ErrorCode::NotReady);   // 아무것도 더하지 않았다
//       }
//       GraphPassAccesses accesses(context.graph);
//       accesses.RenderTarget(context.target, GraphLoadAction::Load);
//       auto added = context.graph.AddPass(Name, GraphPassKind::Raster, GraphPassFlags::None,
//           accesses, [report = context.report](GraphPassContext& pass) noexcept {
//               ... 그린다 ...
//               report.NoteRecorded();
//           });
//       return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
//   }
class RenderTargetPasses {
public:
    // pass를 더한다. 렌더 lane에서 불린다. 그릴 준비가 되었는지를 모두 본 뒤에 첫 pass를 더한다.
    // NotReady면 그래프에 아무것도 더하지 않은 것이고, 렌더러가 다음 프레임에 다시 부른다. 그 밖의
    // 오류는 요청의 결과가 되고 다시 부르지 않는다.
    virtual Result<void> AddPasses(const RenderTargetPassContext& context) const noexcept = 0;

protected:
    ~RenderTargetPasses() = default;
};

} // namespace rocks::render
