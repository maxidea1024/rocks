#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 형식이 만든 파일 하나다(TerrainHeightFileFormat::EncodeHeights). 아직 쓰지 않았다.
struct TerrainEncodedFile {
    String path{TerrainAllocator()};
    Array<uint8> bytes{TerrainAllocator()};
    // 그 파일이 이미 있을 때만 쓴다. 없어도 읽을 수 있지만, 옛것이 남으면 틀리게 읽히는 파일이다.
    bool onlyIfExists = false;
};

} // namespace rocks
