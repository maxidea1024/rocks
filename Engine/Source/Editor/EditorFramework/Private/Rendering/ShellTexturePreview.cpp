#include <EditorFramework/Rendering/ShellTexturePreview.h>

#include "TexturePreviewLaneRenderer.h"
#include "TexturePreviewPacket.h"
#include "TexturePreviewShading.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 셸 텍스처 미리보기 서비스다(Docs/Design/TextureEditor.ko.md 7.2절).
namespace rocks::editor {

namespace {

// 렌더 lane 프레임 함수다.
void RenderTexturePreviewFrame(render::RenderFrameContext& context,
                               TexturePreviewPacket& packet) noexcept {
    if (packet.renderer != nullptr) {
        packet.renderer->Render(context, packet);
    }
}

bool IsFiniteView(const TexturePreviewView& view) noexcept {
    return math::IsFinite(view.lod) && math::IsFinite(view.exposure) &&
           math::IsFinite(view.uvScale.x) && math::IsFinite(view.uvScale.y) &&
           math::IsFinite(view.uvOffset.x) && math::IsFinite(view.uvOffset.y);
}

// 텍스처를 표시할 셰이더 엔트리 자리다(없으면 TexturePreviewKindCount).
uint32 KindOf(const TextureRenderInfo& info) noexcept {
    return FindTexturePreviewKind(info.dimension,
                                  DescribeTexturePreview(info.format, info.swizzle).component);
}

} // namespace

ShellTexturePreview::ShellTexturePreview(Allocator& allocator, ShellSceneRendering& scenes,
                                         TexturePreviewLaneRenderer& laneRenderer) noexcept
    : scenes_(scenes), laneRenderer_(laneRenderer), requests_(allocator) {
}

bool ShellTexturePreview::IsReady() const noexcept {
    return scenes_.Textures() != nullptr;
}

Result<void> ShellTexturePreview::Acquire(AssetId texture) noexcept {
    TextureRenderCache* textures = scenes_.Textures();
    return textures != nullptr ? textures->Acquire(texture)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

void ShellTexturePreview::Release(AssetId texture) noexcept {
    TextureRenderCache* textures = scenes_.Textures();
    if (textures == nullptr || textures->IsShutDown()) {
        return;
    }

    if (auto released = textures->Release(texture); !released) {
        Log::Error(LogEditorFramework, "A previewed texture could not be released ({Error})",
                   ErrorCodeName(released.Error()));
    }
}

bool ShellTexturePreview::Find(AssetId texture, TextureRenderInfo& out) const noexcept {
    const TextureRenderCache* textures = scenes_.Textures();
    return textures != nullptr && textures->Find(texture, out);
}

Result<ui::UiTextureId> ShellTexturePreview::ShareTexture(AssetId texture) noexcept {
    TextureRenderInfo info;
    if (!Find(texture, info) || info.state != TextureRenderState::Ready) {
        return Result<ui::UiTextureId>::Failure(ErrorCode::NotReady);
    }

    if (info.dimension != graphics::TextureDimension::Texture2D) {
        return Result<ui::UiTextureId>::Failure(ErrorCode::Unsupported);
    }

    return scenes_.ShareTexture(info.handle, info.width, info.height);
}

void ShellTexturePreview::UnshareTexture(ui::UiTextureId texture) noexcept {
    scenes_.ReleaseSharedTexture(texture);
}

Result<void> ShellTexturePreview::Draw(ui::UiTextureId target,
                                       const TexturePreviewView& view) noexcept {
    if (scenes_.RenderTargetHandle(target).IsNull() || !IsFiniteView(view)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TextureRenderInfo info;
    if (!Find(view.texture, info) || info.state != TextureRenderState::Ready) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (KindOf(info) == TexturePreviewKindCount) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (Request& request : requests_) {
        if (request.target == target) {
            request.view = view;
            return Result<void>::Success();
        }
    }

    return requests_.TryPushBack(Request{target, view});
}

void ShellTexturePreview::Cancel(ui::UiTextureId target) noexcept {
    for (usize index = 0; index < requests_.Size(); ++index) {
        if (requests_[index].target == target) {
            (void)requests_.TryRemoveAt(index);
            return;
        }
    }
}

bool ShellTexturePreview::IsPending(ui::UiTextureId target) const noexcept {
    for (const Request& request : requests_) {
        if (request.target == target) {
            return true;
        }
    }

    return false;
}

ShellTexturePreview::RequestState
ShellTexturePreview::StateOf(const Request& request) const noexcept {
    TextureRenderInfo info;
    if (scenes_.RenderTargetHandle(request.target).IsNull() || !Find(request.view.texture, info)) {
        return RequestState::Dropped;
    }

    switch (info.state) {
    case TextureRenderState::Loading:
    case TextureRenderState::Uploading:
        return RequestState::Waiting;
    case TextureRenderState::Failed:
    case TextureRenderState::CpuPlaceholder:
        return RequestState::Dropped;
    case TextureRenderState::Ready:
        break;
    }

    // 건 뒤에 새 판으로 바뀌어 표시 셰이더가 없는 형식이 됐으면 그릴 수 없다.
    return KindOf(info) == TexturePreviewKindCount ? RequestState::Dropped : RequestState::Ready;
}

void ShellTexturePreview::Frame() noexcept {
    uint32 ready = 0;
    for (usize index = requests_.Size(); index > 0; --index) {
        const RequestState state = StateOf(requests_[index - 1]);
        if (state == RequestState::Dropped) {
            (void)requests_.TryRemoveAt(index - 1);
        }

        ready += state == RequestState::Ready ? 1u : 0u;
    }

    if (ready == 0) {
        return;
    }

    if (const Result<void> submitted = Submit(ready); !submitted) {
        if (submitted.Error() != reportedError_) {
            reportedError_ = submitted.Error();
            Log::Error(LogEditorFramework,
                       "The texture preview frame could not be submitted ({Error})",
                       ErrorCodeName(submitted.Error()));
        }

        return;
    }

    reportedError_ = ErrorCode::None;
    ++framesSubmitted_;
    for (usize index = requests_.Size(); index > 0; --index) {
        if (StateOf(requests_[index - 1]) == RequestState::Ready) {
            scenes_.NoteTargetDrawn(requests_[index - 1].target);
            (void)requests_.TryRemoveAt(index - 1);
        }
    }
}

Result<void> ShellTexturePreview::Submit(uint32 ready) noexcept {
    render::RenderLane& lane = scenes_.Lane();
    auto begun = lane.BeginFrame();
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    render::FrameTicket ticket = Move(begun.Value());
    auto draws = lane.Arena(ticket).TryNewArray<TexturePreviewDraw>(ready);
    if (!draws) {
        lane.AbandonFrame(Move(ticket));
        return Result<void>::Failure(draws.Error());
    }

    usize next = 0;
    for (const Request& request : requests_) {
        TextureRenderInfo info;
        if (StateOf(request) != RequestState::Ready || !Find(request.view.texture, info)) {
            continue;
        }

        TexturePreviewDraw& draw = draws.Value()[next];
        ++next;
        draw.target = scenes_.RenderTargetHandle(request.target);
        draw.texture = info.handle;
        draw.kind = KindOf(info);
        draw.constants = MakeTexturePreviewConstants(info, request.view);
        draw.background = MakeTexturePreviewBackgroundConstants(request.view);
    }

    TexturePreviewPacket packet;
    packet.renderer = &laneRenderer_;
    packet.draws = Span<const TexturePreviewDraw>(draws.Value().Data(), next);
    auto submitted = lane.SubmitFrame(Move(ticket), Move(packet), &RenderTexturePreviewFrame);
    if (!submitted && ticket.IsValid()) {
        lane.AbandonFrame(Move(ticket));
    }

    return submitted;
}

} // namespace rocks::editor
