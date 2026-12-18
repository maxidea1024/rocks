#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RendererFramePacket.h>
#include <UiRender/LaneUiRenderer.h>

namespace rocks::editor {

namespace {

// 시험 장면 id다(세션은 연결이 주지 않는 값 — 37.10절 2).
constexpr render::RenderSceneId ShellTestSceneId{ShellSceneTestSession, 1, 0};
// 시험 view id다(장면 하나에 view 하나).
constexpr SlotHandle ShellTestViewSlot{0, 1};
// 시험 안개 밀도다(렌더 41.6c절 시험 장면 — Sandbox SceneLaneFog와 같다).
constexpr float ShellTestFogDensity = 2.0e-3f;

} // namespace

ShellSceneRendering::ShellSceneRendering(Allocator& allocator, render::RenderLane& lane,
                                         render::SceneLaneRenderer& laneRenderer,
                                         ui::LaneUiRenderer& ui) noexcept
    : scenes_(lane, laneRenderer), ui_(ui), targets_(allocator), views_(allocator) {
}

ShellSceneRendering::~ShellSceneRendering() noexcept {
    if (targets_.IsEmpty()) {
        return;
    }

    // 패널이 놓지 않은 타깃이다(STD200 — 패널은 닫힐 때 놓는다).
    Log::Warning(LogEditorFramework,
                 "{Count} scene render targets were still held when the shell scene rendering "
                 "closed",
                 targets_.Size());
    for (const ui::UiTextureId target : targets_) {
        ui_.ReleaseTexture(target);
    }

    targets_.Clear();
}

Result<ui::UiTextureId> ShellSceneRendering::CreateRenderTarget(uint32 width,
                                                                uint32 height) noexcept {
    if (width == 0 || height == 0) {
        return Result<ui::UiTextureId>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 먼저 잡는다(만든 뒤 넣지 못해 놓치는 타깃이 없게).
    if (auto reserved = targets_.TryEnsureCapacity(targets_.Size() + 1); !reserved) {
        return Result<ui::UiTextureId>::Failure(reserved.Error());
    }

    ui::UiTextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = ui::UiTextureFormat::Rgba8Srgb;
    desc.usage = ui::UiTextureUsage::RenderTarget;
    desc.sampling = ui::UiTextureSampling::Image;
    auto created = ui_.CreateTexture(desc, Span<const uint8>());
    if (!created) {
        return created;
    }

    (void)targets_.TryPushBack(created.Value());
    return created;
}

Result<void> ShellSceneRendering::ResizeRenderTarget(ui::UiTextureId target, uint32 width,
                                                     uint32 height) noexcept {
    if (!IsOwnTarget(target) || width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ui_.ResizeRenderTarget(target, width, height);
}

void ShellSceneRendering::ReleaseRenderTarget(ui::UiTextureId target) noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        if (targets_[index] != target) {
            continue;
        }

        ui_.ReleaseTexture(target);
        (void)targets_.TryRemoveAt(index);
        // 대기한 시험 프레임이 이 타깃을 가리키면 보내지 않는다(놓은 handle을 그리지 않게).
        if (testFramePending_ && testFrame_.target == target) {
            testFramePending_ = false;
        }

        return;
    }
}

render::RenderHandle
ShellSceneRendering::RenderTargetHandle(ui::UiTextureId target) const noexcept {
    return IsOwnTarget(target) ? ui_.HandleOf(target) : render::RenderHandle{};
}

Result<void> ShellSceneRendering::CaptureRenderTarget(ui::UiTextureId target,
                                                      Array<uint8>& rgba) noexcept {
    if (!IsOwnTarget(target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto capture = ui_.RequestCapture(target);
    if (!capture) {
        return Result<void>::Failure(capture.Error());
    }

    if (auto waited = ui_.WaitCapture(capture.Value()); !waited) {
        return waited;
    }

    return ui_.TakeCapture(capture.Value(), rgba);
}

void ShellSceneRendering::Frame() noexcept {
    // 보낼 것이 없으면 프레임 slot을 잡지 않는다(STD202).
    if (!testFramePending_ && !testRemovePending_) {
        return;
    }

    const Result<void> submitted = SubmitPending();
    testFramePending_ = false;
    testRemovePending_ = false;
    if (!submitted) {
        Log::Error(LogEditorFramework, "The shell scene frame could not be submitted ({Error})",
                   ErrorCodeName(submitted.Error()));
    }
}

Result<void> ShellSceneRendering::SubmitTestFrame(const ShellSceneTestFrame& frame) noexcept {
    if (!IsOwnTarget(frame.target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (testFramePending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    testFrame_ = frame;
    testFramePending_ = true;
    return Result<void>::Success();
}

void ShellSceneRendering::RemoveTestScene() noexcept {
    // 렌더러에 들어간 적 없는 장면은 뺄 것이 없다. 대기한 시험 프레임은 보내지 않는다.
    testFramePending_ = false;
    testRemovePending_ = testSceneLive_;
}

bool ShellSceneRendering::IsOwnTarget(ui::UiTextureId target) const noexcept {
    for (const ui::UiTextureId own : targets_) {
        if (own == target) {
            return true;
        }
    }

    return false;
}

Result<void> ShellSceneRendering::SubmitPending() noexcept {
    auto begun = scenes_.BeginFrame();
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    render::LaneSceneRenderer::Frame frame = Move(begun.Value());
    FrameArena& arena = frame.Arena();
    auto fail = [&](ErrorCode error) noexcept {
        scenes_.Abandon(Move(frame));
        return Result<void>::Failure(error);
    };

    Span<const render::RendererFramePacket> packets;
    if (testFramePending_) {
        // 리사이즈하면 handle이 바뀌므로 보낼 때 다시 읽는다(STD200).
        const render::RenderHandle handle = ui_.HandleOf(testFrame_.target);
        auto described = ui_.DescribeTexture(testFrame_.target);
        if (handle.IsNull() || !described) {
            return fail(described ? ErrorCode::StaleHandle : described.Error());
        }

        auto made = arena.TryNewArray<render::RendererFramePacket>(1);
        auto views = arena.TryNewArray<render::ViewDesc>(1);
        if (!made || !views) {
            return fail(!made ? made.Error() : views.Error());
        }

        const IntVec2 size(static_cast<int32>(described.Value().width),
                           static_cast<int32>(described.Value().height));
        render::ViewDesc& view = views.Value()[0];
        FillEditorViewSettings(view);
        view.id = render::ViewId{ShellTestViewSlot};
        view.renderSize = size;
        view.bufferSize = size;
        view.frameIndex = static_cast<uint32>(framesSubmitted_);
        // 렌더 41.6c절 시험 view 값이다(AA·AO 없음 — 프레임마다 같은 하늘 색).
        view.post.antiAliasing = render::AntiAliasingMethod::None;
        view.post.ambientOcclusionIntensity = 0.0f;
        view.outputTarget = render::RenderTextureRef{handle.slot};
        view.outputTargetSize = size;
        render::RendererFramePacket& packet = made.Value()[0];
        packet.scene = ShellTestSceneId;
        packet.views = Span<const render::ViewDesc>(views.Value().Data(), 1);
        packet.changes.fogChanged = true;
        packet.changes.fog.present = true;
        packet.changes.fog.density[0] = ShellTestFogDensity;
        packet.changes.fog.inscatteringColor = testFrame_.fogColor;
        packets = Span<const render::RendererFramePacket>(made.Value().Data(), 1);
    }

    Span<const render::RenderSceneId> removed;
    if (testRemovePending_) {
        auto ids = arena.TryNewArray<render::RenderSceneId>(1);
        if (!ids) {
            return fail(ids.Error());
        }

        ids.Value()[0] = ShellTestSceneId;
        removed = Span<const render::RenderSceneId>(ids.Value().Data(), 1);
    }

    // 실패하면 Submit이 slot을 버린다.
    if (auto sent = scenes_.Submit(Move(frame), packets, removed, EditorSceneFrameSettings());
        !sent) {
        return sent;
    }

    ++framesSubmitted_;
    // 렌더러는 제거 뒤 packet을 적용하므로 같은 프레임에 둘이 실리면 장면은 다시 산다.
    testSceneLive_ = !packets.IsEmpty() || (testSceneLive_ && removed.IsEmpty());

    return Result<void>::Success();
}

} // namespace rocks::editor
