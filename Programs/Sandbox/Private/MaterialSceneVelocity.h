#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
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
inline constexpr rocks::uint32 MaxVelocitySceneObjects = 8;

using VelocitySceneCheck = void (*)(bool, const char*) noexcept;

// velocity 장면 하나에서 읽은 값이다.
struct VelocitySceneReadback {
    explicit VelocitySceneReadback(rocks::Allocator& allocator) noexcept
        : velocity(allocator), velocityDepth(allocator),
          depth{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    // 둘째 프레임 SceneVelocity의 화면 이동(화소마다 half 둘)과, 깊이 비·화소 표시(half 둘 — 형식에
    // 없으면 비어 있다)다.
    rocks::Array<rocks::uint8> velocity;
    rocks::Array<rocks::uint8> velocityDepth;
    // 프레임마다의 장면 깊이(화소마다 float — 깊이 형식이 D32FloatS8Uint가 아니면 비어 있다)다.
    rocks::Array<rocks::uint8> depth[VelocitySceneFrames];
};

// velocity를 대조하는 장면(WV·TV·MV) 하나다. RunVelocityScene이 두 프레임을 그리고 check에 넘긴다.
struct VelocitySceneCase {
    // 시험 출력에 쓰는 이름이다.
    const char* name = "";
    rocks::render::RenderSceneId id;
    // cube 수다(MaxVelocitySceneObjects까지).
    rocks::uint32 objectCount = 0;
    // step번째 프레임의 local → world다.
    rocks::Mat4d (*transform)(rocks::uint32 index, rocks::uint32 step) noexcept = nullptr;
    // 첫 프레임에 넣는 나머지 설정이다(없으면 nullptr).
    void (*setup)(rocks::uint32 index, rocks::render::RenderInstanceDesc& desc) noexcept = nullptr;
    // 물결 재질의 최대 WPO 변위(cm)다(0 = 제한 없음).
    float offsetLimit = 0.0f;
    void (*check)(const VelocitySceneReadback& read, VelocitySceneCheck check) noexcept = nullptr;
};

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

// 장면 WV다. limited는 물결 재질에 VelocitySceneOffsetLimit을 준 run인가다. 머티리얼은 호출자가
// VelocitySceneObject 순서로 준다.
VelocitySceneCase MaterialVelocitySceneCase(bool limited) noexcept;

} // namespace sandbox
