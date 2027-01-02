#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Renderer/PolyteSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Polyte culling이 읽는 view 하나와 그 표의 행이다(Docs/Design/Polyte 5.2절, 배치는
// Shared/PolyteCullLayout.h).
namespace rocks::render {

struct ViewConstants;

// 한 프레임의 카메라다.
struct PolyteCullCamera {
    // 카메라 상대 world → clip(jitter 포함)과 view → clip이다.
    shader::ShaderFloat4x4 translatedToClip;
    shader::ShaderFloat4x4 viewToClip;
    shader::ShaderFloat3 positionHigh;
    shader::ShaderFloat3 positionLow;
    IntVec2 viewSize;
    // furthest HZB mip 0의 크기와 mip 수다. HZB가 없으면 0이다.
    IntVec2 hzbSize;
    uint32 hzbMips = 0;
};

// 직교 투영의 카메라인가다.
ROCKS_RENDERER_API bool IsOrthographicPolyteCamera(const PolyteCullCamera& camera) noexcept;

// 볼 인스턴스 하나다. row의 위쪽 bit는 플래그다(Shared/PolyteCullLayout.h PolyteAlwaysVisible·
// PolyteWritesVelocity).
struct PolyteCullCandidate {
    uint32 row = 0;
    uint32 view = 0;
};

// 가상 그림자에서 인스턴스 구간(InstanceRun)의 payload다(Docs/Design/VirtualShadows 14.9절). 광원
// 하나의 view는 맵마다 mip의 수만큼 이어져 있고, 구간의 mask는 그 광원에서 그릴 맵(지역 광원은 면,
// 방향광은 단계)의 bit다. 셰이더가 읽는 배치이고, Shared/PolyteCullLayout.h와 같은지는
// PolyteCullGpu.cpp가 static_assert로 묶는다.
struct PolyteMapRun {
    // PolyteCullCandidate::row에서 플래그가 시작하는 bit다.
    static constexpr uint32 RowBits = 24;
    // payload에서 첫 view가 차지하는 아래 bit다. 위는 플래그다.
    static constexpr uint32 ViewBits = 12;
    static constexpr uint32 ViewMask = (1u << ViewBits) - 1u;

    // firstView는 광원의 첫 view로 1 << ViewBits보다 작다. flags는 PolyteCullCandidate::row의
    // 플래그다. PolyteDrawsStatic이면 정적 층에 그린다.
    static constexpr uint32 Payload(uint32 firstView, uint32 flags) noexcept {
        return flags >> RowBits << ViewBits | firstView;
    }

    static constexpr uint32 FirstView(uint32 payload) noexcept {
        return payload & ViewMask;
    }

    static constexpr uint32 Flags(uint32 payload) noexcept {
        return payload >> ViewBits << RowBits;
    }
};

// 보이는 cluster를 그리는 방식이다.
enum class PolyteRasterMode : uint8 {
    // 모서리의 화면 길이로 고른다.
    Auto,
    // 가까운 평면에 걸친 것만 빼고 소프트웨어로 그린다. 모서리가 64 픽셀보다 길면 다 그려지지
    // 않으므로 시험과 진단에만 쓴다.
    Software,
    Hardware
};

// PolyteCullView::noiseFrame이 처음으로 돌아가는 프레임 수다(PolyteNoiseFrameCount).
inline constexpr uint32 PolyteNoiseFrames = 1024;

// 인스턴스의 그리기 거리를 재는 카메라 수의 상한이다(MaxShadowCullCameras와 같다).
inline constexpr usize PolyteCullCameraCount = 4;

struct PolyteCullView {
    PolyteCullCamera current;
    PolyteCullCamera previous;
    // 보는 방향이다(단위 길이).
    shader::ShaderFloat3 forward;
    // 가까운 평면의 거리(cm)다.
    float nearPlane = 1.0f;
    // 거짓이면 가까운 평면으로 자르지 않는다. 직교 투영(방향광 그림자)에서만 끈다.
    bool nearClip = true;
    // previous가 이전 프레임의 화면이고 그 HZB가 있다. 카메라가 끊긴 프레임은 거짓이다.
    bool occlusion = false;
    // 장면을 보는 view다. 그 page 요청은 그림자나 카드의 요청보다 먼저 올린다.
    bool primary = false;
    PolyteRasterMode raster = PolyteRasterMode::Auto;
    // voxel이 일부만 가리는 칸을 고르는 잡음의 프레임(PolyteNoiseFrames로 나눈 나머지를 쓴다)이다.
    // temporal AA가 프레임을 섞는 view만 프레임마다 바꾼다. 그림자처럼 여러 프레임을 두고 쓰는
    // view는 0이다.
    uint32 noiseFrame = 0;
    // 인스턴스 묶음의 그리기 거리를 재는 카메라다. current 카메라에 상대적인 world 위치(xyz)이고,
    // 어느 하나에서 거리 안이면 그린다. 0개면 거리로 빼지 않는다(Renderer 55.5절).
    shader::ShaderFloat4 cullCameras[PolyteCullCameraCount] = {};
    uint32 cullCameraCount = 0;
    // 가상 그림자의 view만 쓴다: VirtualShadowMapList의 맵 번호와 그 맵의 mip이다.
    uint32 shadowMap = 0;
    uint32 shadowMip = 0;
};

// 장면 view의 상수가 정한 카메라로 view를 만든다. forward는 보는 방향(단위 길이), size는 그리는
// 대상의 크기다. HZB는 없고 가림을 보지 않는다. 그리기 거리는 이 카메라에서 잰다. 잡음은 상수의
// temporal AA 표본 수가 1보다 클 때만 프레임마다 바뀐다.
//
// 사용 예: views.TryPushBack(MakePolyteCullView(constants, forward, renderSize));
ROCKS_RENDERER_API PolyteCullView MakePolyteCullView(const ViewConstants& constants,
                                                     const shader::ShaderFloat3& forward,
                                                     IntVec2 size) noexcept;

// 표 한 view의 float4 수다(PolyteViewFloat4Count).
inline constexpr usize PolyteCullViewRows = 21;

// view를 표의 행(out은 PolyteCullViewRows개)으로 적는다. 화면 높이와 투영, settings의 두 픽셀
// 한계가 LOD 배율을 정한다. 이전 프레임과 투영 방식(직교인가)이 다르면 가림 시험을 끈다.
//
// 사용 예:
//   shader::ShaderFloat4 rows[PolyteCullViewRows];
//   EncodePolyteCullView(view, settings, rows);
ROCKS_RENDERER_API void EncodePolyteCullView(const PolyteCullView& view,
                                             const PolyteSettings& settings,
                                             Span<shader::ShaderFloat4> out) noexcept;

} // namespace rocks::render
