#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshCards.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SceneInstance.h>

// 장면 RD(Radia 카드 캡처 — Docs/Design/Renderer 37.5g절 RD3c)다. 돌리고 늘린 cube 넷(한 변
// 100 cm)의 카드를 찍고, surface cache atlas를 읽어 texel마다 깊이·색·법선·자체 발광을 CPU 식과
// 대조한다. 카드는 cube 면보다 넓고 면에서 떨어져 있어, 표면이 없는 texel과 0이 아닌 깊이도 본다.
namespace sandbox {

// 호출자가 이 순서로 머티리얼을 준다.
enum class RadiaCardSceneObject : rocks::uint8 {
    // M_RadiaCard다. 색이 메시 공간의 자리이고 법선은 고정된 world 방향이다. 마스크가 0이라
    // 화면에는 보이지 않지만 카드에는 남는다.
    Position,
    // 같은 머티리얼이고 뒤집힌 변환이다.
    MirroredPosition,
    // M_LitConstant다. 금속의 반사가 확산에 더해진다.
    Metallic,
    // M_Masked다. 마스크 텍스처와 상관없이 모두 남는다.
    Masked,
    Count
};

inline constexpr rocks::uint32 RadiaCardSceneObjectCount =
    static_cast<rocks::uint32>(RadiaCardSceneObject::Count);

inline constexpr rocks::render::RenderSceneId RadiaCardSceneId{73, 1, 0};

// 앞의 둘은 채우기를 끈 프레임, 뒤의 둘은 켠 프레임이다. 짝마다 둘째 프레임에서 atlas를 읽는다.
// 첫 프레임의 내용이 남아 있어야 한다.
inline constexpr rocks::uint32 RadiaCardSceneFrames = 4;
constexpr bool RadiaCardSceneDilates(rocks::uint32 frame) noexcept {
    return frame >= 2;
}

constexpr bool RadiaCardSceneReads(rocks::uint32 frame) noexcept {
    return (frame & 1u) != 0;
}

// 물체를 어떻게 놓는가다. 두 방법의 카드가 같은 식을 따라야 한다.
enum class RadiaCardSceneMode : rocks::uint8 {
    // 물체마다 낱개 메시다.
    Meshes,
    // 머티리얼마다 인스턴스 묶음 하나다(55.5절 RSI3b). 앞의 두 물체가 한 묶음의 떨어진 자리다.
    Groups,
    Count
};

inline constexpr rocks::uint32 RadiaCardSceneGroupCount = 3;

// 물체를 그리는 장면 행과 자리다.
rocks::render::SceneInstance RadiaCardSceneInstance(RadiaCardSceneMode mode,
                                                    RadiaCardSceneObject object) noexcept;

// 묶음 셋의 추가와 갱신이다(materials는 물체마다 하나이고 이 객체보다 오래 산다). 컴포넌트가
// 회전하고 커서 인스턴스의 변환이 물체의 변환과 다르다. adds와 updates가 이 객체의 칸을 가리킨다.
struct RadiaCardSceneGroups {
    RadiaCardSceneGroups(rocks::render::RenderMeshId mesh,
                         rocks::Span<const rocks::render::RenderMaterialId> materials) noexcept;
    RadiaCardSceneGroups(const RadiaCardSceneGroups&) = delete;
    RadiaCardSceneGroups& operator=(const RadiaCardSceneGroups&) = delete;

    rocks::uint32 slots[RadiaCardSceneObjectCount] = {};
    rocks::render::RenderInstanceMatrix locals[RadiaCardSceneObjectCount];
    rocks::uint8 flags[RadiaCardSceneObjectCount] = {};
    rocks::uint32 generations[RadiaCardSceneObjectCount] = {};
    float randoms[RadiaCardSceneObjectCount] = {};
    rocks::render::RenderInstanceAdd adds[RadiaCardSceneGroupCount];
    rocks::render::RenderInstanceGroupUpdate updates[RadiaCardSceneGroupCount];
};

// 원점 둘레 메시의 카드 여섯이다. desc가 cards를 가리킨다. 기본은 cube 메시의 것이다.
struct RadiaCardSceneCards {
    RadiaCardSceneCards() noexcept;
    // 메시의 반 크기, 카드의 평면 반 폭, 카드 상자의 앞면까지의 거리와 깊이 반 크기(cm)다.
    RadiaCardSceneCards(float meshHalf, float cardHalf, float front, float depthHalf) noexcept;
    RadiaCardSceneCards(const RadiaCardSceneCards&) = delete;
    RadiaCardSceneCards& operator=(const RadiaCardSceneCards&) = delete;

    rocks::render::RenderMeshCard cards[rocks::render::RenderMeshCardDirections];
    rocks::render::RenderMeshCardsDesc desc;
};

rocks::Mat4d RadiaCardSceneTransform(RadiaCardSceneObject object) noexcept;
rocks::render::ViewDesc MakeRadiaCardSceneView() noexcept;
rocks::render::RendererSystemSettings RadiaCardSceneSettings(rocks::uint32 frame) noexcept;

// atlas 넷에서 읽은 값이다(한 변 size texel, 줄 사이 빈 곳 없음).
struct RadiaCardSceneReadback {
    explicit RadiaCardSceneReadback(rocks::Allocator& allocator) noexcept
        : depth(allocator), albedo(allocator), normal(allocator), emissive(allocator) {
    }

    rocks::uint32 size = 0;
    // R16Unorm, RGBA8Unorm, RG8Unorm, RG11B10Ufloat다.
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> albedo;
    rocks::Array<rocks::uint8> normal;
    rocks::Array<rocks::uint8> emissive;
};

// atlas의 texel 하나를 푼 값이다.
struct RadiaCardTexelValue {
    // 표면이 있는가다.
    bool valid = false;
    // 카드의 앞면이 0, 뒷면이 1이다.
    double depth = 0.0;
    rocks::Vec3d color;
    // 카드 공간의 법선이다.
    double normalX = 0.0;
    double normalY = 0.0;
    rocks::Vec3d emissive;
};

RadiaCardTexelValue RadiaCardTexelAt(const RadiaCardSceneReadback& read,
                                     rocks::usize index) noexcept;

using RadiaCardSceneCheck = void (*)(bool, const char*) noexcept;

// radia는 그 프레임을 적용한 뒤의 장면이다.
void CheckRadiaCardScene(const rocks::render::RadiaScene& radia, RadiaCardSceneMode mode,
                         const RadiaCardSceneReadback& read, bool dilated,
                         RadiaCardSceneCheck check) noexcept;

} // namespace sandbox
