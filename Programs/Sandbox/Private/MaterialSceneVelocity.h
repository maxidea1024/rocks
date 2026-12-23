#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

// 장면 WV(머티리얼 velocity와 WPO 제한·끄기 — Docs/Design/Renderer 53.5절 FU5)다. 원점 카메라가
// +X의 cube 여섯(한 변 100 cm)을 두 프레임 보고, 둘째 프레임의 velocity를 CPU 식과 대조한다. 물결
// 재질은 시간 × 100 cm만큼 위로 올라간다.
namespace sandbox {

inline constexpr rocks::IntVec2 VelocitySceneSize(256, 128);
inline constexpr rocks::uint32 VelocitySceneFrames = 2;

// 왼쪽(−Y)부터 cube 순서다.
enum class VelocitySceneObject : rocks::uint8 {
    // 마스크 재질이고 둘째 프레임에 +Y로 움직인다. 버린 화소에는 velocity가 없다.
    MovingMasked,
    // 물결 재질이고 물체는 서 있다. 그래도 velocity가 있다.
    Waving,
    // 물결 재질인데 WPO 평가를 껐다. 제자리이고 velocity가 없다.
    WavingOff,
    // 물결 재질인데 끄기 거리보다 멀다. 제자리이고 velocity 0을 쓴다.
    WavingFar,
    // 화소를 뒤로 미는(PDO) 재질이고 둘째 프레임에 +Y로 움직인다.
    MovingPushed,
    // 서 있고 화소 애니메이션이 켜진 재질이다. velocity 0과 표시를 쓴다(54.1절 5).
    Animated,
    Count
};

inline constexpr rocks::uint32 VelocitySceneObjectCount =
    static_cast<rocks::uint32>(VelocitySceneObject::Count);

// 최대 WPO 변위(cm)다. 둘째 프레임에서 현재 변위(30)는 넘고 이전 변위(20)는 넘지 않는다.
inline constexpr float VelocitySceneOffsetLimit = 25.0f;

rocks::render::ViewDesc MakeVelocitySceneView(rocks::render::RenderPath path,
                                              rocks::uint32 step) noexcept;

// step번째 프레임의 local → world와, 첫 프레임에 넣는 WPO 설정이다.
rocks::Mat4d VelocitySceneTransform(VelocitySceneObject object, rocks::uint32 step) noexcept;
void SetVelocitySceneOffset(VelocitySceneObject object,
                            rocks::render::RenderInstanceDesc& desc) noexcept;

using VelocitySceneCheck = void (*)(bool, const char*) noexcept;

// velocity는 둘째 프레임 SceneVelocity의 화면 이동(half 둘, VelocitySceneSize), depth는 깊이 비와
// 화소 표시(half 둘 — 형식에 없으면 비어 있다)이고, limited는 물결 재질에
// VelocitySceneOffsetLimit을 준 run인가다.
void CheckVelocityScene(const rocks::Array<rocks::uint8>& velocity,
                        const rocks::Array<rocks::uint8>& depth, bool limited,
                        VelocitySceneCheck check) noexcept;

} // namespace sandbox
