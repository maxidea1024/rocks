#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/RoughRefraction.h>

#include "MaterialSceneDecals.h"

// 장면 RR(거친 굴절 — Docs/Design/Renderer 53.10절 FU10)이다. 원점 카메라가 왼쪽과 오른쪽 색이 다른
// 벽을 보고, 벽 앞에 거친 굴절 판 둘이 위아래로 서서 화면을 덮는다. 판은 빛나지 않고 뒤를 절반만
// 통과시키며 화면 위치를 옮기지 않으므로, 화면에는 흐려진 벽 경계만 남는다. 위 판은 굴절 coverage를
// 쓰지 않고(M_RoughRefractionIgnored) 아래 판은 쓴다(M_RoughRefraction).
namespace sandbox {

enum class RoughRefractionObject : rocks::uint8 {
    LeftWall,
    RightWall,
    UpperPanel,
    LowerPanel,
    Count
};

inline constexpr rocks::uint32 RoughRefractionObjectCount =
    static_cast<rocks::uint32>(RoughRefractionObject::Count);

enum class RoughRefractionFrame : rocks::uint8 {
    // 판이 카메라 가까이 있어 벽이 멀다.
    WideBlur,
    // 판을 벽 쪽으로 옮긴다.
    NarrowBlur,
    // 흐림을 끈다. 판은 첫 프레임 자리로 돌아간다.
    BlurOff,
    // 배경 TAA와 흔들기를 켠다. 첫 프레임은 이력이 없고 다음 프레임은 있다.
    TemporalStart,
    TemporalContinue,
    Count
};

inline constexpr rocks::uint32 RoughRefractionFrameCount =
    static_cast<rocks::uint32>(RoughRefractionFrame::Count);

rocks::render::ViewDesc MakeRoughRefractionView(rocks::render::RenderPath path,
                                                RoughRefractionFrame frame) noexcept;

rocks::render::RoughRefractionSettings
RoughRefractionSceneSettings(RoughRefractionFrame frame) noexcept;

rocks::Mat4d RoughRefractionTransform(RoughRefractionObject object,
                                      RoughRefractionFrame frame) noexcept;

// 벽 왼쪽과 오른쪽의 선형 emissive다(시험 머티리얼 원본의 값).
struct RoughRefractionWall {
    rocks::Vec3d left;
    rocks::Vec3d right;
};

// color는 그 프레임의 장면 색(1표본 RGBA16F, view bufferSize)이다. label은 로그에 쓴다.
void CheckRoughRefraction(const char* label, RoughRefractionFrame frame,
                          const rocks::render::RenderView& view, const RoughRefractionWall& wall,
                          const rocks::Array<rocks::uint8>& color, DecalCheck check) noexcept;

} // namespace sandbox
