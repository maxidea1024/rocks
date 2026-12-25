#pragma once

#include "TexturePreviewPacket.h"
#include "TexturePreviewShading.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphResourcePool.h>

namespace rocks::render {

class EngineRenderResources;

} // namespace rocks::render

namespace rocks::editor {

// 렌더 lane에서 텍스처 미리보기를 그리는 객체다(Docs/Design/TextureEditor.ko.md 7.2절). 엔진 셰이더
// TextureInspector 엔트리마다 파이프라인 요청 하나를 만들어 두고, 그리기마다 전체화면 pass 둘로
// 렌더 타깃을 채운다: 배경(TexturePreviewBackground), 그 위에 알파로 섞는 텍스처. 표시 식과 채널은
// 셰이더 상수가 정한다.
//
// 사용 예(처리기 — 렌더 lane):
//   OnLaneStart: preview.Open(context, resources);
//   OnLaneStop:  preview.Close();
//   (프레임은 ShellTexturePreview::Frame이 보낸 함수가 Render를 부른다.)
//
// 셰이더 교체: 감시 재컴파일이 엔진 셰이더 집합을 바꾸면(적용은 UI 프레임이 한다) 다음 Render가 새
// 집합으로 요청을 다시 만든다. 다시 만들지 못하면 Error를 남기고 앞 집합으로 계속 그린다.
//
// 스레드: 렌더 lane 전용이다(생성·소멸은 lane 밖이어도 된다).
class TexturePreviewLaneRenderer final {
public:
    explicit TexturePreviewLaneRenderer(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    TexturePreviewLaneRenderer(const TexturePreviewLaneRenderer&) = delete;
    TexturePreviewLaneRenderer& operator=(const TexturePreviewLaneRenderer&) = delete;

    // 셰이더 엔트리를 찾아 파이프라인 요청을 만들고 resources의 집합 교체를 따른다(resources는 열린
    // 엔진 자원이고 Close까지 산다). 실패하면 연 것을 되돌린다. 오류: 이미 열림 Busy, 집합이
    // 준비되지 않음 NotReady, 엔트리·텍스처 이름이 없음 NotFound(옛 쿠킹), 할당 실패.
    Result<void> Open(render::RenderLaneContext& context,
                      render::EngineRenderResources& resources) noexcept;
    // 바뀌지 않는 집합 하나로 연다(시험). shaders는 Close나 다음 AdoptShaders까지 산다. 오류는 위와
    // 같다.
    Result<void> Open(render::RenderLaneContext& context, render::ShaderSet& shaders) noexcept;
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return pool_ != nullptr;
    }

    // 요청을 shaders로 다시 만들고 앞 집합의 파이프라인을 놓는다. 실패하면 앞 집합을 그대로 쓴다.
    // 오류: 열지 않음·집합이 준비되지 않음 NotReady, 엔트리·텍스처 이름이 없음 NotFound.
    Result<void> AdoptShaders(render::ShaderSet& shaders) noexcept;

    // packet의 그리기를 차례로 그린다. 텍스처가 아직 장치에 없는 그리기는 건너뛴다(Warning).
    // 그래프 실패는 Error와 lane 실패로 남긴다.
    void Render(render::RenderFrameContext& context, const TexturePreviewPacket& packet) noexcept;

private:
    // 집합 하나로 만든 파이프라인 요청이다.
    struct Requests {
        render::GraphicsPipelineRequest background{};
        render::GraphicsPipelineRequest kinds[TexturePreviewKindCount] = {};
        uint32 textureSlots[TexturePreviewKindCount] = {};
    };

    static Result<void> PrepareRequests(render::ShaderSet& shaders, Requests& out) noexcept;
    // 엔진 자원의 집합이 바뀌었으면 옮겨 간다.
    void FollowShaders() noexcept;

    Allocator& allocator_;
    UniquePtr<render::PipelineCache> cache_;
    UniquePtr<render::GraphResourcePool> pool_;
    Requests requests_{};
    // 요청이 가리키는 집합이다. lease를 쥐어 교체된 뒤에도 요청이 가리키는 집합이 산다.
    render::ShaderSet* shaders_ = nullptr;
    render::EngineRenderResources* resources_ = nullptr;
    // 옮겨 가지 못한 집합의 epoch다(같은 집합을 프레임마다 다시 시도하지 않는다).
    uint64 rejectedEpoch_ = 0;
};

} // namespace rocks::editor
