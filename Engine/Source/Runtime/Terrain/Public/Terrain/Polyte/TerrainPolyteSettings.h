#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

class TerrainProxy;

// 지형 Polyte 메시의 모양을 정하는 값이다(Docs/Design/Terrain 16.3절). TerrainProxy의 "Polyte"
// 속성에서 정하고 묶음(TerrainPolyteGroup)과 레시피(TerrainPolyteRecipe)에 적는다. 메시를 만드는
// 쪽은 proxy를 보지 않고 이 값만 쓴다.
//
// 사용 예(저장 전 처리):
//   auto settings = TerrainPolyteSettings::Decide(proxy, proxyScale);
//   if (!settings) { return settings.Error(); }
//   group.settings = settings.Value();
ROCKS_STRUCT()
struct TerrainPolyteSettings {
    ROCKS_GENERATED_BODY()

    // 위치 정밀도의 범위다. Polyte 빌드가 받는 범위와 같다: 밖의 값은 같은 메시가 된다.
    static constexpr int32 MinPositionPrecision = -20;
    static constexpr int32 MaxPositionPrecision = 43;

    static constexpr float DefaultMaxEdgeLengthFactor = 16.0f;

    // component 한 변의 subsection 수다(TerrainProxy::numSubsections).
    ROCKS_PROPERTY()
    int32 numSubsections = 1;

    // 삼각형을 만드는 heightmap mip이다.
    ROCKS_PROPERTY()
    int32 lodIndex = 0;

    // 위치 격자의 간격은 2^-positionPrecision이다(메시의 로컬 단위). 지형의 scale까지 넣어 정한
    // 값이고 속성의 값이 아니다.
    ROCKS_PROPERTY()
    int32 positionPrecision = 0;

    // 줄인 삼각형의 가장 긴 모서리 배수다(VirtualGeometrySettings::maxEdgeLengthFactor).
    ROCKS_PROPERTY()
    float maxEdgeLengthFactor = DefaultMaxEdgeLengthFactor;

    // 바깥 변에 아래로 내린 한 줄을 두는지와 그 깊이다(지형 로컬 단위). 없으면 깊이는 0이다.
    ROCKS_PROPERTY()
    bool hasSkirt = false;

    ROCKS_PROPERTY()
    float skirtDepth = 0.0f;

    friend bool operator==(const TerrainPolyteSettings&,
                           const TerrainPolyteSettings&) noexcept = default;

    // 값이 범위 안인지다. 아니면 InvalidArgument다. 저장된 레벨을 읽을 때도 부른다. lodIndex의
    // 위쪽은 component 크기를 아는 쪽이 MaxLodIndex로 본다.
    ROCKS_TERRAIN_API static Result<void> Validate(const TerrainPolyteSettings& settings) noexcept;

    // subsection 크기가 허락하는 가장 낮은 LOD다(UE MakeAsyncNaniteBuildData의 clamp —
    // CeilLogTwo(quad 수 + 1) − 1). subsectionSizeQuads는 TerrainSizing이 허용하는 값이어야 한다.
    //
    // 예: MaxLodIndex(63) == 5, MaxLodIndex(7) == 2.
    static constexpr int32 MaxLodIndex(int32 subsectionSizeQuads) noexcept {
        int32 levels = 0;
        while ((1 << levels) < subsectionSizeQuads + 1) {
            ++levels;
        }

        return levels - 1;
    }

#if ROCKS_WITH_EDITOR_DATA
    // proxy의 속성과 Actor의 world scale에서 정한다. LOD는 MaxLodIndex로, 정밀도는 위 범위로
    // 자른다. 음수인 모서리 배수와 skirt 깊이는 0이다. 오류: 허용 밖 subsection 값, 유한하지 않은
    // 실수, 0이거나 유한하지 않은 scale InvalidArgument.
    ROCKS_TERRAIN_API static Result<TerrainPolyteSettings> Decide(const TerrainProxy& proxy,
                                                                  const Vec3d& scale) noexcept;
#endif
};

} // namespace rocks
