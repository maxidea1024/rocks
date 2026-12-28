#pragma once

#include "ProceduralMeshSceneWorld.h"
#include "TerrainWorldSceneRenderer.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 장면 PM이 그린 프레임을 읽고 견주는 도구다(Docs/Design/DynamicMesh 4.4·6.6절). 카메라는 원점에서
// +X를 보고 화각은 90도다. x 앞의 점 (x, y, z)는 화면 (절반 + y / x × 절반, 절반 − z / x × 절반)에
// 온다.
namespace sandbox {

inline constexpr rocks::int32 ProceduralSceneSize = 256;
// 메시를 세우는 거리다(cm).
inline constexpr float ProceduralSceneFar = 400.0f;

// 화면 픽셀 하나의 자리다.
struct ProceduralScenePixel {
    static ProceduralScenePixel Of(double x, double y, double z) noexcept;

    rocks::usize index = 0;
};

// 깊이 비트다. 아무것도 그리지 않은 자리는 0이고, reversed-Z라 가까울수록 크다.
rocks::uint32 DepthAt(const TerrainWorldSceneFrame& frame, ProceduralScenePixel pixel) noexcept;
bool SameColor(const TerrainWorldSceneFrame& left, ProceduralScenePixel leftPixel,
               const TerrainWorldSceneFrame& right, ProceduralScenePixel rightPixel) noexcept;
// 표시 색에서 channel(0 = 빨강, 1 = 초록, 2 = 파랑)이 나머지 둘보다 큰지다.
bool IsMostly(const TerrainWorldSceneFrame& frame, ProceduralScenePixel pixel,
              rocks::uint32 channel) noexcept;

// World를 count번 진행하며 그리고 마지막 프레임을 out에 읽는다.
bool DrawSceneFrames(ProceduralMeshSceneWorld& world, TerrainWorldSceneRenderer& renderer,
                     rocks::uint32 count, TerrainWorldSceneFrame& out) noexcept;

// 프레임들을 왼쪽부터 이어 붙여 <name>_<장치>.png로 쓴다.
bool WriteScenePicture(const TerrainWorldSceneInput& host, rocks::StringView name,
                       rocks::Span<const TerrainWorldSceneFrame* const> frames) noexcept;

} // namespace sandbox
