#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderData/ViewDesc.h>

// 노출 readback과 자동 노출 전 배율이다(Docs/Design/Renderer 51.4.1절 PP1a — UE
// FSceneViewState::FEyeAdaptationManager 읽기 ring·FViewInfo::UpdatePreExposure). 노출 pass 뒤
// readback CS가 노출 texel(float 넷)과 평균 지역 노출(float 하나)을 bit 그대로 RGBA8 8 × 1 판에
// 쓰고(texel 하나 = float 하나, 작은 끝 byte 순), 렌더러가 다음 프레임 AddScenePasses 시작에 그
// 판을 장치 readback으로 요청한다. 준비된 값은 그다음 프레임들의 노출 전 배율이 된다.
//
// 사용 예(view마다 — Renderer::BuildViews):
//   render::PreExposureInputs inputs;
//   inputs.mode = view.preExposureMode;
//   inputs.feedback = feedbackOfView;
//   const render::PreExposureDecision decided = render::DecidePreExposure(inputs);
//   view.preExposure = decided.preExposure;
//   view.exposureReadback = decided.readback;
namespace rocks::render {

// view마다 readback ring 칸 수다(UE MAX_READBACK_BUFFERS).
inline constexpr uint32 ExposureReadbackRingSize = 4;
// ring이 가득 차 요청을 건너뛴 프레임이 이만큼 이어지면 Warning을 한 번 남긴다(51.4.1절 PP1a — 회수
// CollectSceneExposureReadbacks를 빠뜨린 호출자나 GPU 정체).
inline constexpr uint32 ExposureReadbackStallFrames = 16;
// readback 판 texel 수(RGBA8 — float 하나가 texel 하나)와 쓰는 float 수(노출 texel 넷 + 평균 지역
// 노출)·byte 수다.
inline constexpr uint32 ExposureReadbackWidth = 8;
inline constexpr uint32 ExposureReadbackFloatCount = 5;
inline constexpr usize ExposureReadbackBytes = ExposureReadbackWidth * 4;
// scene color tint 휘도 하한이다(UE UpdatePreExposure max(·, 0.0001)).
inline constexpr float PreExposureMinTintLuminance = 0.0001f;

// view의 직전 노출 값이다(UE LastExposure·LastAverageSceneLuminance·LastAverageLocalExposure —
// 처음 값 0·0·1, UE SafeRelease).
struct ViewExposureFeedback {
    float lastExposure = 0.0f;
    float lastAverageSceneLuminance = 0.0f;
    float lastAverageLocalExposure = 1.0f;
};

// readback 판 하나의 값이다(노출 texel = PostExposure RGBA — x 노출 배율, z 평균 휘도).
struct ExposureReadbackValues {
    float exposure[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float averageLocalExposure = 1.0f;
};

// view의 직전 노출 값을 주는 쪽이다(RendererGpu — readback ring 주인). Renderer::BuildViews가
// Automatic view마다 묻는다. 모르는 장면·view면 처음 값이다.
class ExposureFeedbackSource {
public:
    virtual ViewExposureFeedback ExposureFeedbackOf(RenderSceneId scene,
                                                    ViewId view) const noexcept = 0;

protected:
    ~ExposureFeedbackSource() = default;
};

// 노출 전 배율을 정하는 입력이다(UE UpdatePreExposure의 값들).
struct PreExposureInputs {
    PreExposureMode mode = PreExposureMode::Fixed;
    // Fixed 값(ViewDesc::preExposure)이다.
    float fixedPreExposure = 1.0f;
    // 노출이 표시에 영향을 주는가다(UE EyeAdaptation::IsPreExposureRelevant — RenderView
    // postProcessing, Unlit·Wireframe은 거짓).
    bool relevant = true;
    // CVar 고정값(0 이하면 없음 — ViewDesc::preExposureOverride)이다.
    float overrideValue = 0.0f;
    // 수동 노출인가와 이번 프레임 고정 노출 배율이다(UE AEM_Manual·GetEyeAdaptationFixedExposure).
    bool manualExposure = false;
    float fixedExposure = 1.0f;
    // scene color tint 휘도다(PP4 전에는 1).
    float tintLuminance = 1.0f;
    ViewExposureFeedback feedback;
};

struct PreExposureDecision {
    float preExposure = 1.0f;
    // 이 view의 노출 readback을 회수·요청하는가다(UE bUpdateLastExposure).
    bool readback = false;
};

// UE 우선순위대로 정한다: Fixed면 그 값, 아니면 관련 없으면 1, 고정값이 있으면 그 값, 아니면
// max(tint, 0.0001) × (수동이면 고정 노출, 아니면 직전 노출 > 0이면 그 값·아니면 1) × 직전 평균
// 지역 노출이고 readback을 한다.
ROCKS_RENDERER_API PreExposureDecision DecidePreExposure(const PreExposureInputs& inputs) noexcept;

// 값을 판 byte(ExposureReadbackBytes — 쓰지 않는 texel은 0)로 쓴다(CPU 참조·시험).
ROCKS_RENDERER_API void EncodeExposureReadback(const ExposureReadbackValues& values,
                                               Span<uint8> bytes) noexcept;

// 판 byte(ExposureReadbackBytes 이상)를 값으로 읽는다.
ROCKS_RENDERER_API ExposureReadbackValues DecodeExposureReadback(Span<const uint8> bytes) noexcept;

// 쓸 수 있는 값인가다(다섯 float 유한, 노출 배율·평균 지역 노출 > 0 — 51.4.1절, 아니면 그 칸을
// 버리고 앞 값을 둔다).
ROCKS_RENDERER_API bool ExposureReadbackUsable(const ExposureReadbackValues& values) noexcept;

// 쓸 수 있는 판 값의 직전 노출 값이다(UE UpdateLastExposureFromBuffer — x·z·평균 지역 노출).
ROCKS_RENDERER_API ViewExposureFeedback
ExposureFeedbackFrom(const ExposureReadbackValues& values) noexcept;

// view 하나의 readback ring이다(UE ExposureReadbackBuffers·WriteIndex·NumPending).
struct ExposureReadbackRing {
    graphics::ReadbackHandle slots[ExposureReadbackRingSize]{};
    uint32 writeIndex = 0;
    uint32 pending = 0;

    bool Full() const noexcept {
        return pending >= ExposureReadbackRingSize;
    }

    // 가장 오래된 대기 칸이다(pending > 0일 때).
    graphics::ReadbackHandle Oldest() const noexcept {
        return slots[(writeIndex + ExposureReadbackRingSize - pending) % ExposureReadbackRingSize];
    }

    void PopOldest() noexcept {
        slots[(writeIndex + ExposureReadbackRingSize - pending) % ExposureReadbackRingSize] = {};
        --pending;
    }

    // 새 요청을 넣는다(Full이 아닐 때).
    void Push(graphics::ReadbackHandle handle) noexcept {
        slots[writeIndex] = handle;
        writeIndex = (writeIndex + 1) % ExposureReadbackRingSize;
        ++pending;
    }
};

// ring 회수 결과다.
struct ExposureReadbackCollect {
    // 준비된 칸이 있었는가와 그 가운데 가장 새 칸 값이다(UE GetLatestReadbackBuffer).
    bool ready = false;
    ExposureReadbackValues latest;
    // 회수 오류로 버린 칸 수다.
    uint32 failed = 0;
};

// 오래된 칸부터 준비된 칸을 모두 회수한다(준비되지 않은 칸에서 멈춘다 — UE 순서). tryRead(handle,
// bytes)는 Result<bool>(준비되면 참 — Device::TryReadback), release(handle)는 칸을 놓는다(회수·오류
// 칸 모두).
template <class TryRead, class Release>
ExposureReadbackCollect CollectExposureReadbacks(ExposureReadbackRing& ring, TryRead&& tryRead,
                                                 Release&& release) noexcept {
    ExposureReadbackCollect out;
    uint8 bytes[ExposureReadbackBytes] = {};
    while (ring.pending > 0) {
        const graphics::ReadbackHandle handle = ring.Oldest();
        const Result<bool> read = tryRead(handle, Span<uint8>(bytes));
        if (read && !read.Value()) {
            break;
        }

        if (read) {
            out.ready = true;
            out.latest = DecodeExposureReadback(Span<const uint8>(bytes));
        } else {
            ++out.failed;
        }

        release(handle);
        ring.PopOldest();
    }

    return out;
}

} // namespace rocks::render
