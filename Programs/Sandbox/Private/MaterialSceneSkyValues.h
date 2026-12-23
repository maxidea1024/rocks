#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 SV(재질의 하늘 값과 대기 보정 — Docs/Design/Renderer 53.6절 FU6)다. 프레임 일곱을 그린다.
// - 화면을 채운 판이 하늘·주 방향 광원 노드의 값을 4 × 4칸에 하나씩 낸다(M_SkyValues). 칸마다 CPU
//   참조와 같아야 한다.
// - 직교 view의 하늘이 화소마다 다른 시작점에서 본 참조와 같다.
// - 큰 지붕이 대기에 그림자를 드리우면 지평선 위 하늘이 어두워지고, 광원 속성을 끄면 그대로다.
// - 높은 곳의 판이 받는 해의 색이 화소별 투과율을 켜면 참조 비율만큼 바뀐다.
// - 대기 밖에서 본 우주·대기의 테·지면이 화소마다 참조와 같다(53.12절 FU12).
namespace sandbox {

inline constexpr rocks::IntVec2 SkyValueSceneSize(64, 64);

enum class SkyValueFrame : rocks::uint8 {
    Values,
    Orthographic,
    RoofWithoutShadow,
    RoofShadow,
    GroundColor,
    PixelColor,
    OutsideAtmosphere,
    Count
};

inline constexpr rocks::uint32 SkyValueFrameCount =
    static_cast<rocks::uint32>(SkyValueFrame::Count);

// 장면의 물체다. 프레임마다 한 물체만 보이거나 아무것도 보이지 않는다.
enum class SkyValueObject : rocks::uint8 {
    // 노드 값을 내는 판(M_SkyValues)이다.
    ValuePlate,
    // 그림자를 드리우는 큰 지붕이다.
    Roof,
    // 8 km 높이의 DefaultLit 판이다.
    LitPlate,
    Count
};

inline constexpr rocks::uint32 SkyValueObjectCount =
    static_cast<rocks::uint32>(SkyValueObject::Count);
// LitPlate가 쓰는 시험 머티리얼(M_LitConstant)의 emissive다.
inline constexpr double SkyValueLitEmissive = 0.01;

rocks::render::ViewDesc MakeSkyValueView(SkyValueFrame frame,
                                         rocks::render::RenderPath path) noexcept;
// 물체(cube mesh, 한 변 100 cm)의 local → world와 그 프레임의 인스턴스 flag다.
rocks::Mat4d SkyValueTransform(SkyValueObject object) noexcept;
rocks::uint32 SkyValueInstanceFlags(SkyValueObject object, SkyValueFrame frame) noexcept;
// 대기 광원 0(해)과 1(달 — 주 방향 광원)이다.
rocks::render::RenderLightDesc SkyValueSun(SkyValueFrame frame) noexcept;
rocks::render::RenderLightDesc SkyValueMoon(SkyValueFrame frame) noexcept;
rocks::render::RenderSkyLightDesc SkyValueSkyLight(SkyValueFrame frame) noexcept;

using SkyValueSceneCheck = void (*)(bool, const char*) noexcept;

struct SkyValueSceneImages {
    explicit SkyValueSceneImages(rocks::Allocator& allocator) noexcept
        : frames{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)} {
        static_assert(SkyValueFrameCount == 7,
                      "SkyValueSceneImages initializes one image per frame");
    }

    // 장면 색(RGBA16F, SkyValueSceneSize)이다.
    rocks::Array<rocks::uint8> frames[SkyValueFrameCount];
};

// atmosphere는 장면에 준 대기다. allocator는 CPU 참조 LUT에 쓴다.
void CheckSkyValueScene(const SkyValueSceneImages& images,
                        const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                        rocks::render::RenderPath path, rocks::Allocator& allocator,
                        SkyValueSceneCheck check) noexcept;

} // namespace sandbox
