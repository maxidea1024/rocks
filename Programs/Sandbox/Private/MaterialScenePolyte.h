#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 PY(Polyte 셰이딩 — Docs/Design/Polyte 6.2.3절과 6.1.2절)다. 같은 구 둘을 보통 메시와
// Polyte로 그려 GBuffer, 장면 색, velocity를 대조한다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는
// tangent를 UV에서 만들며 뒤집힌 변환이다. 광원은 없다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteSceneId{76, 1, 0};
inline constexpr rocks::uint32 PolyteSceneObjects = 2;
inline constexpr rocks::IntVec2 PolyteSceneSize{512, 256};
// 움직임이 되풀이되는 프레임 수다. 다층 저장이 값을 흩는 잡음의 주기(프레임 번호의 8주기)와 같다.
inline constexpr rocks::uint32 PolyteScenePhases = 8;

enum class PolyteSceneCase : rocks::uint8 {
    // 서 있는 두 구다. 위 반구는 M_PolyteAttributes(UV 둘, 정점 색, 화면 미분, tangent 공간 법선),
    // 아래 반구는 엔진 기본 머티리얼이다. velocity는 아무도 쓰지 않는다.
    Still,
    // 왼쪽 구는 움직이고(마스크, motion vector offset과 temporal 반응성), 오른쪽 구는 서서
    // 머티리얼만 움직인다(WPO와 PDO, M_PolyteAttributes).
    Moving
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
    {PolyteSceneCase::Moving, true, true, "moving, layered storage"}};

// phase는 PolyteScenePhases보다 작다.
rocks::Mat4d PolyteSceneTransform(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
rocks::render::ViewDesc MakePolyteSceneView(rocks::uint32 phase) noexcept;
// polyte가 거짓이면 보통 메시로 그린다. 참이면 원래 삼각형을 그대로 고른다.
rocks::render::RendererSystemSettings PolyteSceneSettings(bool polyte) noexcept;

// 읽은 그림이다(줄 사이 빈 곳 없음). RGB10A2, RGBA8, RGBA8(sRGB), RGBA16Float, RGBA16Float다.
struct PolyteSceneImages {
    explicit PolyteSceneImages(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), sceneColor(allocator),
          velocity(allocator) {
    }

    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> sceneColor;
    rocks::Array<rocks::uint8> velocity;
};

using PolyteSceneCheck = void (*)(bool, const char*) noexcept;

void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;

} // namespace sandbox
