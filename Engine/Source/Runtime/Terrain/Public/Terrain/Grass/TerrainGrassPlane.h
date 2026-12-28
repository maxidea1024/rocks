#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// grass map에서 grass 이름 하나의 weight 평면이다(Docs/Design/Terrain 6.8.2절). weights는 component
// 정점 (componentSizeQuads + 1)²개를 행 우선으로 둔 8 bit 값이다.
//
// 이름은 글자로 갖는다: grass map은 이름 풀이 없는 작업 스레드와 파일이 읽는다. key는 name의
// NameKey이고(TerrainGrassMap::TryCreate가 채운다) 찾기와 순서는 key로 한다.
struct TerrainGrassPlane {
    String name{TerrainAllocator()};
    NameKey key;
    Array<uint8> weights{TerrainAllocator()};
};

} // namespace rocks
