#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>

namespace rocks {

class TerrainInfo;
class World;

// 지형의 주인이 가진 edit layer를 아래부터 out에 더한다. component를 빌리지 않으므로 layer만 볼 때
// TerrainWorldEdit::Open 대신 쓴다. 실패는 Error 로그(지형 GUID와 layer 번호)와 그 오류다.
//
// 사용 예:
//   Array<TerrainWorldEditLayer> layers(TerrainAllocator());
//   if (auto read = ReadTerrainWorldEditLayers(world, info, layers); !read) { return read; }
ROCKS_TERRAINTOOLS_API Result<void>
ReadTerrainWorldEditLayers(World& world, const TerrainInfo& info,
                           Array<TerrainWorldEditLayer>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
