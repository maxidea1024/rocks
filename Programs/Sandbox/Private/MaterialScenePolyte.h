#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 PY(Polyte 셰이딩 — Docs/Design/Polyte 6.2.3절과 6.1.2절)다. 같은 구 둘을 보통 메시와
// Polyte로 그려 GBuffer, 장면 색, velocity를 대조한다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는
// tangent를 UV에서 만들며 뒤집힌 변환이다. 그림자를 보는 그림에만 광원이 있다(5.8.2절). 편집
// 그림은 custom depth와 스텐실, hit proxy, 선택 코드도 대조한다(5.8.3절).
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteSceneId{76, 1, 0};
inline constexpr rocks::uint32 PolyteSceneObjects = 2;
// 그림자를 보는 그림은 그림자를 받을 벽(왼쪽 구를 누른 것)을 더 놓는다.
inline constexpr rocks::uint32 PolyteSceneMaxInstances = PolyteSceneObjects + 1;
inline constexpr rocks::uint32 PolyteSceneLights = 3;
inline constexpr rocks::IntVec2 PolyteSceneSize{512, 256};
// 움직임이 되풀이되는 프레임 수다. 다층 저장이 값을 흩는 잡음의 주기(프레임 번호의 8주기)와 같다.
inline constexpr rocks::uint32 PolyteScenePhases = 8;

enum class PolyteSceneCase : rocks::uint8 {
    // 서 있는 두 구다. 위 반구는 M_PolyteAttributes(UV 둘, 정점 색, 화면 미분, tangent 공간 법선),
    // 아래 반구는 엔진 기본 머티리얼이다. velocity는 아무도 쓰지 않는다.
    Still,
    // 왼쪽 구는 움직이고(마스크, motion vector offset과 temporal 반응성), 오른쪽 구는 서서
    // 머티리얼만 움직인다(WPO와 PDO, M_PolyteAttributes).
    Moving,
    // 서 있는 두 구가 방향광, spot, point의 그림자를 벽과 서로에게 드리운다. 왼쪽 구는 마스크와
    // 양면 그림자, 오른쪽 구는 WPO와 PDO다.
    Shadowed,
    // Shadowed의 머티리얼을 쓴 두 구가 서로 다른 스텐실로 custom depth를 쓰고, 왼쪽 구는 선택,
    // 오른쪽 구는 하위 선택이다. 광원은 없다.
    Editor
};

struct PolyteSceneRun {
    PolyteSceneCase scene = PolyteSceneCase::Still;
    bool layered = false;
    bool depthPrepass = true;
    const char* name = "";
};

inline constexpr PolyteSceneRun PolyteSceneRuns[] = {
    {PolyteSceneCase::Still, false, true, "still, GBuffer storage"},
    {PolyteSceneCase::Still, true, true, "still, layered storage"},
    {PolyteSceneCase::Moving, false, true, "moving, GBuffer storage"},
    {PolyteSceneCase::Moving, false, false, "moving, GBuffer storage without a depth prepass"},
    {PolyteSceneCase::Moving, true, true, "moving, layered storage"},
    {PolyteSceneCase::Shadowed, false, true, "with shadows"},
    {PolyteSceneCase::Editor, false, true, "custom depth, picking and selection"}};

constexpr rocks::uint32 PolyteSceneInstanceCount(PolyteSceneCase scene) noexcept {
    return scene == PolyteSceneCase::Shadowed ? PolyteSceneMaxInstances : PolyteSceneObjects;
}

// 그림자를 보는 그림의 광원이다(방향광, spot, point).
rocks::render::RenderLightDesc PolyteSceneLight(rocks::uint32 index, bool shadows) noexcept;
// 편집 그림에서 구가 custom depth에 쓰는 스텐실이다. 오른쪽 구는 mask가 값의 한 bit만 남긴다.
rocks::render::RenderCustomDepthDesc PolyteSceneCustomDepth(PolyteSceneCase scene,
                                                            rocks::uint32 object) noexcept;
// 편집 그림에서 구의 선택 표시(RenderInstanceFlagBits)다.
rocks::uint32 PolyteSceneEditorFlags(PolyteSceneCase scene, rocks::uint32 object) noexcept;
// phase는 PolyteScenePhases보다 작다.
rocks::Mat4d PolyteSceneTransform(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
rocks::render::ViewDesc MakePolyteSceneView(PolyteSceneCase scene, rocks::uint32 phase) noexcept;
// polyte가 거짓이면 보통 메시로 그린다. 참이면 원래 삼각형을 그대로 고른다.
rocks::render::RendererSystemSettings PolyteSceneSettings(bool polyte) noexcept;

// 읽은 그림이다(줄 사이 빈 곳 없음). RGB10A2, RGBA8, RGBA8(sRGB), RGBA16Float, RGBA16Float다.
struct PolyteSceneImages {
    explicit PolyteSceneImages(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), sceneColor(allocator),
          velocity(allocator), customDepth(allocator), customStencil(allocator),
          hitProxy(allocator), selection(allocator) {
    }

    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> sceneColor;
    rocks::Array<rocks::uint8> velocity;
    // 편집 그림에만 있다: 장치 깊이, 스텐실, GPU Scene 행 + 1(RGBA8), 선택 코드(R8)다.
    rocks::Array<float> customDepth;
    rocks::Array<rocks::uint8> customStencil;
    rocks::Array<rocks::uint8> hitProxy;
    rocks::Array<rocks::uint8> selection;
};

using PolyteSceneCheck = void (*)(bool, const char*) noexcept;

void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 편집 그림의 custom depth, 스텐실, hit proxy, 선택 코드를 대조한다.
void CheckPolyteSceneEditor(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                            PolyteSceneCheck check) noexcept;
// 그림자가 화면에서 뚜렷한지 본다. 그렇지 않으면 위의 대조가 그림자를 보지 않는다.
void CheckPolyteSceneShadows(const PolyteSceneImages& shadowed, const PolyteSceneImages& unshadowed,
                             PolyteSceneCheck check) noexcept;

} // namespace sandbox
