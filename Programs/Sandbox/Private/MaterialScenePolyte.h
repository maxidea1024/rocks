#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 PY(Polyte 셰이딩 — Docs/Design/Polyte 6.2.3절)다. 같은 구 둘을 보통 메시와 Polyte로 그려
// GBuffer와 장면 색을 대조한다. 구마다 위 반구는 M_PolyteAttributes(UV 둘, 정점 색, 화면 미분,
// tangent 공간 법선), 아래 반구는 엔진 기본 머티리얼이다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는
// tangent를 UV에서 만들며 뒤집힌 변환이다. 광원은 없다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteSceneId{76, 1, 0};
inline constexpr rocks::uint32 PolyteSceneObjects = 2;
inline constexpr rocks::IntVec2 PolyteSceneSize{512, 256};

rocks::Mat4d PolyteSceneTransform(rocks::uint32 object) noexcept;
rocks::render::ViewDesc MakePolyteSceneView() noexcept;
// polyte가 거짓이면 보통 메시로 그린다. 참이면 원래 삼각형을 그대로 고른다.
rocks::render::RendererSystemSettings PolyteSceneSettings(bool polyte) noexcept;

// 읽은 그림이다(줄 사이 빈 곳 없음). RGB10A2, RGBA8, RGBA8(sRGB), RGBA16Float다.
struct PolyteSceneImages {
    explicit PolyteSceneImages(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), sceneColor(allocator) {
    }

    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> sceneColor;
};

using PolyteSceneCheck = void (*)(bool, const char*) noexcept;

// storage는 출력에 쓰는 표면 저장의 이름이다.
void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const char* storage, PolyteSceneCheck check) noexcept;

} // namespace sandbox
