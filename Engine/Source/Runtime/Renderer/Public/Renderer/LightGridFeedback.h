#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Renderer/ReadbackRing.h>

// light grid 목록이 모자란지 알리는 진단이다(Docs/Design/Renderer 53.4절 FU4 — UE
// LightGridFeedbackStatus). 목록이 차면 그 뒤 셀은 view의 모든 local 광원을 돈다. 그림은 맞고
// 느려진다. GPU가 (필요한 항목 수, 용량)을 작은 텍스처에 쓰고, 렌더러가 몇 프레임 뒤 읽어 Warning을
// 남긴다. 프레임마다 한 view만 본다.
namespace rocks::render {

// 판의 texel 수(RGBA8 — uint 하나가 texel 하나)와 byte 수, 형식이다. 셰이더는
// /Engine/Private/Lighting/LightGridFeedback.rsf다.
inline constexpr uint32 LightGridFeedbackWidth = 2;
inline constexpr usize LightGridFeedbackBytes = LightGridFeedbackWidth * 4;
inline constexpr graphics::PixelFormat LightGridFeedbackFormat = graphics::PixelFormat::RGBA8Unorm;

struct LightGridFeedback {
    // 모든 셀 목록에 필요한 항목 수다.
    uint32 demand = 0;
    // 목록이 담을 수 있는 항목 수다.
    uint32 capacity = 0;
};

// 판 byte(LightGridFeedbackBytes 이상, 작은 끝)를 읽는다.
ROCKS_RENDERER_API LightGridFeedback DecodeLightGridFeedback(Span<const uint8> bytes) noexcept;

// 장면 하나의 진단 상태다.
struct LightGridFeedbackState {
    ReadbackRing ring;
    // 볼 view를 돌아가며 고르는 차례다.
    uint32 turn = 0;
    // 마지막으로 읽은 값이다.
    LightGridFeedback latest;
    // 넘쳤다고 알린 용량 가운데 가장 큰 것이다(UE capacity high-water mark).
    uint32 reportedCapacity = 0;
    // 읽기나 요청이 실패했다고 알렸는가(한 번)다.
    bool failureReported = false;
};

// 새 값을 상태에 넣는다. 넘쳤고 그 용량을 아직 알리지 않았으면 참이다(Warning을 남길 때).
ROCKS_RENDERER_API bool AcceptLightGridFeedback(LightGridFeedbackState& state,
                                                const LightGridFeedback& feedback) noexcept;

} // namespace rocks::render
