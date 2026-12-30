#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainInfo;

// Inspector의 "Information" 줄이 보이는 값이다(Docs/Design/Terrain 9.8.5절 — UE
// FLandscapeProxyUIDetails). 크기는 quad가 아니라 정점 수다. 고른 Actor마다 달라 하나로 말할 수
// 없는 값은 비어 있다.
struct TerrainProxyInformation {
    int32 componentVertices = 0;
    int32 numSubsections = 0;
    // 고른 Actor 자신의 component 수와, 그 component들을 둘러싼 크기다. region을 하나라도 골랐으면
    // region만 본다. component가 없는 Actor의 크기는 0이다.
    Optional<int32> componentCount;
    Optional<IntVec2> resolution;
    // 지형 전체의 것이다. region 수는 주인을 세지 않는다.
    int32 regionCount = 0;
    int32 totalComponentCount = 0;
    IntVec2 overallResolution;
};

// info의 지형에서 고른 proxies(주인이나 region)의 값을 센다. 할당에 실패하면 비어 있다.
//
// 사용 예:
//   if (const auto shown = ReadTerrainProxyInformation(*info, proxies.View())) {
//       Show(shown->totalComponentCount);
//   }
Optional<TerrainProxyInformation>
ReadTerrainProxyInformation(const TerrainInfo& info, Span<const ObjectHandle> proxies) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
