#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>

// light grid 넘침 진단의 readback이다(Docs/Design/Renderer 53.4절 FU4). 판은 AddScenePasses가
// 그리고 export한다. 다음 AddScenePasses가 요청하고, 그 뒤 프레임의 CollectSceneReadbacks가 읽는다.
namespace rocks::render {

LightGridFeedback RendererGpu::LightGridFeedbackOf(RenderSceneId scene) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    return buffers != nullptr ? buffers->lightGridFeedback.latest : LightGridFeedback{};
}

void RendererGpu::CollectLightGridFeedback(graphics::Device& device,
                                           SceneBuffers& buffers) noexcept {
    LightGridFeedbackState& state = buffers.lightGridFeedback;
    while (state.ring.pending > 0) {
        uint8 bytes[LightGridFeedbackBytes] = {};
        const graphics::ReadbackHandle handle = state.ring.Oldest();
        const Result<bool> read = device.TryReadback(handle, Span<uint8>(bytes));
        if (read && !read.Value()) {
            return;
        }

        device.ReleaseReadback(handle);
        state.ring.PopOldest();
        if (!read) {
            if (!state.failureReported) {
                state.failureReported = true;
                Log::Error(LogRenderer,
                           "Light grid feedback could not be read: {Error}; list overflow is not "
                           "reported for that frame",
                           ErrorCodeName(read.Error()));
            }

            continue;
        }

        const LightGridFeedback feedback = DecodeLightGridFeedback(Span<const uint8>(bytes));
        if (AcceptLightGridFeedback(state, feedback)) {
            Log::Warning(LogRenderer,
                         "Light grid lists need {Demand} entries but hold {Capacity}; the cells "
                         "that do not fit shade every visible local light, which is slower but "
                         "looks the same. Raise render.light_grid.max_lights_per_cell",
                         feedback.demand, feedback.capacity);
        }
    }
}

void RendererGpu::RequestLightGridFeedback(graphics::Device& device, RenderHandleTable& handles,
                                           SceneBuffers& buffers,
                                           Array<RenderHandle>& retired) noexcept {
    const RenderHandle board = buffers.latestLightGridFeedback;
    buffers.latestLightGridFeedback = {};
    if (board.IsNull()) {
        return;
    }

    LightGridFeedbackState& state = buffers.lightGridFeedback;
    // 고리가 차면 이번 판은 건너뛴다(진단이라 빠져도 된다).
    if (!state.ring.Full()) {
        auto texture = handles.Texture(board);
        auto requested = texture ? device.RequestReadback(texture.Value())
                                 : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            state.ring.Push(requested.Value().handle);
        } else if (!state.failureReported) {
            state.failureReported = true;
            Log::Error(LogRenderer,
                       "Light grid feedback could not be requested: {Error}; list overflow is not "
                       "reported",
                       ErrorCodeName(requested.Error()));
        }
    }

    // 판은 요청 뒤 이번 프레임에 회수한다(복사가 먼저다). 자리는 AddScenePasses가 잡아 두었다.
    if (auto pushed = retired.TryPushBack(board); !pushed) {
        Log::Error(LogRenderer,
                   "Light grid feedback handle {Index} could not be handed back for retire: "
                   "{Error}",
                   board.slot.index, ErrorCodeName(pushed.Error()));
    }
}

void RendererGpu::ReleaseLightGridFeedback(graphics::Device& device, SceneBuffers& buffers,
                                           Array<RenderHandle>& retired) noexcept {
    ReadbackRing& ring = buffers.lightGridFeedback.ring;
    while (ring.pending > 0) {
        device.ReleaseReadback(ring.Oldest());
        ring.PopOldest();
    }

    if (buffers.latestLightGridFeedback.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(buffers.latestLightGridFeedback); !pushed) {
        Log::Error(LogRenderer,
                   "Light grid feedback handle {Index} could not be handed back for retire: "
                   "{Error}",
                   buffers.latestLightGridFeedback.slot.index, ErrorCodeName(pushed.Error()));
    }

    buffers.latestLightGridFeedback = {};
}

} // namespace rocks::render
