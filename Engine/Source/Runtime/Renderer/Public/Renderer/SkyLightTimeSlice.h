#pragma once

#include <Base/Types.h>

// 실시간 sky light capture의 시간 분할이다(Docs/Design/Renderer 43.5e절 BW4 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp:1227–1440). 첫 프레임은 한 프레임에 모두 찍고, 그 뒤는
// 12 상태(하늘 면 → 구름 면 → capture mip → mip 0 면 둘씩 필터 → 상위 mip 필터 → irradiance)를
// 프레임에 나눠 work cube에 만든 뒤 ready cube와 바꾼다. 렌더러(RendererGpu)가 장면마다 상태를 두고
// 프레임마다 AdvanceSkyLightTimeSlice가 정한 일을 한다.
//
// 사용 예(실시간 capture sky가 있는 프레임마다):
//   const render::SkyLightTimeSliceWork work =
//       render::AdvanceSkyLightTimeSlice(state, settings, resolution, mipCount);
//   if (work.swapped) { /* ready·work cube를 바꾼다 */ }
//   switch (work.task) { ... }
namespace rocks::render {

// 상태 수와 기본 면 수(UE TimeSliceCount 12, SkyCloudCubeFacePerFrame 기본 2 — 60 Hz 권장)다.
inline constexpr uint32 SkyLightTimeSliceStateCount = 12;
inline constexpr uint32 SkyLightTimeSliceDefaultFacesPerFrame = 2;

// 설정이다(render.sky_light.real_time_capture.time_slice·faces_per_frame — RendererGpuDesc).
struct SkyLightTimeSliceSettings {
    // 나눠 찍는가다(끄면 매 프레임 한 프레임에 모두 찍는다).
    bool enabled = true;
    // 하늘·구름 상태가 한 프레임에 처리하는 cube 면 수다(1–6으로 자른다).
    uint32 facesPerFrame = SkyLightTimeSliceDefaultFacesPerFrame;
};

// 첫 프레임 판정 단계다(UE EFirstFrameState).
enum class SkyLightTimeSlicePhase : uint8 {
    Init,
    FirstFrame,
    BeyondFirstFrame
};

// 장면 하나의 시간 분할 상태다. 처음 값(Init)이면 다음 프레임에 모두 찍는다.
struct SkyLightTimeSliceState {
    SkyLightTimeSlicePhase phase = SkyLightTimeSlicePhase::Init;
    // 지금 상태(−1은 모두 찍은 직후 — 다음 프레임이 상태 0이다)와 하늘·구름 상태의 면 위치다.
    int32 step = -1;
    uint32 subStep = 0;
    // 셰이딩이 읽는 convolved cube 번호(0·1 — 다른 쪽이 work)다.
    uint32 readyIndex = 0;
    // 마지막으로 찍은 cube 크기다(바뀌면 모두 다시 찍는다 — 43.5e절 주의).
    uint32 resolution = 0;
};

// 이번 프레임의 일이다.
enum class SkyLightTimeSliceTask : uint8 {
    // 한 프레임에 모두(capture → mip → 필터 → irradiance) 찍어 ready cube에 쓴다.
    Full,
    // 일이 없다(마지막 mip이 없는 필터 상태).
    Idle,
    // 하늘 면 [firstFace, firstFace + faceCount)를 capture cube mip 0에 찍는다.
    Sky,
    // 구름 면 [firstFace, firstFace + faceCount)를 추적해 capture cube mip 0에 합성하고 아래쪽
    // 반구 색을 적용한다(구름이 없어도 합성 pass는 아래쪽 반구 때문에 돈다 — 44장 VC6d 세부).
    Cloud,
    // capture cube의 mip 1..을 만든다.
    CaptureMips,
    // work cube의 mip [firstMip, firstMip + mipCount), 면 [firstFace, firstFace + faceCount)를
    // 필터한다.
    Filter,
    // work cube에서 irradiance를 만든다(셰이딩이 바로 쓴다 — UE와 같다).
    Irradiance
};

struct SkyLightTimeSliceWork {
    SkyLightTimeSliceTask task = SkyLightTimeSliceTask::Full;
    uint32 firstFace = 0;
    uint32 faceCount = 0;
    uint32 firstMip = 0;
    uint32 mipCount = 0;
    // 이번 프레임 시작에 ready·work cube를 바꿨는가다(직전 한 바퀴가 끝났다).
    bool swapped = false;
};

// 이번 프레임의 일을 정하고 상태를 나아가게 한다. resolution은 cube 크기, cubeMipCount는 그 mip 수
// (SkyLightCubeMipCount)다. 시간 분할 끔·첫 프레임·크기 변경은 Full이다(readyIndex 0).
ROCKS_RENDERER_API SkyLightTimeSliceWork
AdvanceSkyLightTimeSlice(SkyLightTimeSliceState& state, const SkyLightTimeSliceSettings& settings,
                         uint32 resolution, uint32 cubeMipCount) noexcept;

} // namespace rocks::render
