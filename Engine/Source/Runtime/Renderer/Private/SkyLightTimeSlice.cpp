#include <Renderer/SkyLightTimeSlice.h>

// 실시간 sky light capture 시간 분할 상태 기계다(Docs/Design/Renderer 43.5e절 BW4 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp:1227–1440).
namespace rocks::render {

namespace {

constexpr uint32 SkyTimeSliceCubeFaces = 6;
// 상태 번호(UE Capture.State)다.
constexpr int32 SkyTimeSliceSkyStep = 0;
constexpr int32 SkyTimeSliceCloudStep = 1;
constexpr int32 SkyTimeSliceCaptureMipsStep = 2;
constexpr int32 SkyTimeSliceMip0FirstStep = 3;
constexpr int32 SkyTimeSliceMip0LastStep = 5;
constexpr int32 SkyTimeSliceMip1Step = 6;
constexpr int32 SkyTimeSliceMip3Step = 8;
constexpr int32 SkyTimeSliceMip45Step = 9;
constexpr int32 SkyTimeSliceMip6Step = 10;
constexpr int32 SkyTimeSliceIrradianceStep = 11;
// mip 0 필터 상태가 한 번에 다루는 면 수(UE 두 면씩)다.
constexpr uint32 SkyTimeSliceMip0Faces = 2;

uint32 SkyTimeSliceClampFaces(uint32 faces) noexcept {
    return faces < 1u ? 1u : (faces > SkyTimeSliceCubeFaces ? SkyTimeSliceCubeFaces : faces);
}

SkyLightTimeSliceWork SkyTimeSliceFilter(uint32 firstMip, uint32 mipCount, uint32 firstFace,
                                         uint32 faceCount) noexcept {
    SkyLightTimeSliceWork work;
    work.task = SkyLightTimeSliceTask::Filter;
    work.firstMip = firstMip;
    work.mipCount = mipCount;
    work.firstFace = firstFace;
    work.faceCount = faceCount;
    return work;
}

SkyLightTimeSliceWork SkyTimeSliceIdle() noexcept {
    SkyLightTimeSliceWork work;
    work.task = SkyLightTimeSliceTask::Idle;
    return work;
}

} // namespace

SkyLightTimeSliceWork AdvanceSkyLightTimeSlice(SkyLightTimeSliceState& state,
                                               const SkyLightTimeSliceSettings& settings,
                                               uint32 resolution, uint32 cubeMipCount) noexcept {
    // 시간 분할을 끄면 첫 프레임 판정을 되돌린다(UE :1253–1256). 크기가 바뀌면 새 크기의 빈 cube를
    // 읽지 않게 다시 처음부터 한다(43.5e절 — UE는 되돌리지 않는다).
    if (!settings.enabled || state.resolution != resolution) {
        state.phase = SkyLightTimeSlicePhase::Init;
    }

    state.resolution = resolution;
    if (settings.enabled) {
        if (state.phase == SkyLightTimeSlicePhase::Init) {
            state.phase = SkyLightTimeSlicePhase::FirstFrame;
        } else if (state.phase == SkyLightTimeSlicePhase::FirstFrame) {
            state.phase = SkyLightTimeSlicePhase::BeyondFirstFrame;
        }
    }

    SkyLightTimeSliceWork work;
    if (!settings.enabled || state.phase != SkyLightTimeSlicePhase::BeyondFirstFrame) {
        // 한 프레임에 모두 찍어 ready(0)에 쓰고 시간 분할을 처음(−1)으로 둔다(UE :1259–1294).
        state.readyIndex = 0;
        state.step = -1;
        state.subStep = 0;
        work.task = SkyLightTimeSliceTask::Full;
        return work;
    }

    // 하늘·구름 상태는 여섯 면을 다 처리해야 다음 상태로 간다. 한 바퀴가 끝나면 ready·work를
    // 바꾼다(UE :1317–1350).
    const uint32 step = SkyTimeSliceClampFaces(settings.facesPerFrame);
    bool stepDone = true;
    if (state.step == SkyTimeSliceSkyStep || state.step == SkyTimeSliceCloudStep) {
        const uint32 lastEnd = state.subStep + step;
        stepDone = lastEnd >= SkyTimeSliceCubeFaces;
        state.subStep = stepDone ? 0u : lastEnd;
    }

    if (stepDone) {
        ++state.step;
        if (state.step >= static_cast<int32>(SkyLightTimeSliceStateCount)) {
            state.readyIndex = 1u - state.readyIndex;
            state.step = 0;
            state.subStep = 0;
            work.swapped = true;
        }
    }

    const uint32 firstFace = state.subStep;
    const uint32 endFace =
        firstFace + step > SkyTimeSliceCubeFaces ? SkyTimeSliceCubeFaces : firstFace + step;
    const uint32 lastMip = cubeMipCount == 0 ? 0u : cubeMipCount - 1u;
    SkyLightTimeSliceWork chosen;
    if (state.step == SkyTimeSliceSkyStep) {
        chosen.task = SkyLightTimeSliceTask::Sky;
        chosen.firstFace = firstFace;
        chosen.faceCount = endFace - firstFace;
    } else if (state.step == SkyTimeSliceCloudStep) {
        chosen.task = SkyLightTimeSliceTask::Cloud;
        chosen.firstFace = firstFace;
        chosen.faceCount = endFace - firstFace;
    } else if (state.step == SkyTimeSliceCaptureMipsStep) {
        chosen.task = SkyLightTimeSliceTask::CaptureMips;
    } else if (state.step >= SkyTimeSliceMip0FirstStep && state.step <= SkyTimeSliceMip0LastStep) {
        const uint32 pair = static_cast<uint32>(state.step - SkyTimeSliceMip0FirstStep);
        chosen = SkyTimeSliceFilter(0, 1, pair * SkyTimeSliceMip0Faces, SkyTimeSliceMip0Faces);
    } else if (state.step >= SkyTimeSliceMip1Step && state.step <= SkyTimeSliceMip3Step) {
        const uint32 mip = static_cast<uint32>(state.step - SkyTimeSliceMip1Step) + 1u;
        chosen = lastMip >= mip ? SkyTimeSliceFilter(mip, 1, 0, SkyTimeSliceCubeFaces)
                                : SkyTimeSliceIdle();
    } else if (state.step == SkyTimeSliceMip45Step) {
        chosen = lastMip >= 5u   ? SkyTimeSliceFilter(4, 2, 0, SkyTimeSliceCubeFaces)
                 : lastMip >= 4u ? SkyTimeSliceFilter(4, 1, 0, SkyTimeSliceCubeFaces)
                                 : SkyTimeSliceIdle();
    } else if (state.step == SkyTimeSliceMip6Step) {
        chosen = lastMip >= 6u ? SkyTimeSliceFilter(6, lastMip - 5u, 0, SkyTimeSliceCubeFaces)
                               : SkyTimeSliceIdle();
    } else if (state.step == SkyTimeSliceIrradianceStep) {
        chosen.task = SkyLightTimeSliceTask::Irradiance;
    }

    chosen.swapped = work.swapped;
    return chosen;
}

} // namespace rocks::render
