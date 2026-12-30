#pragma once

#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 머티리얼의 grass 이름 하나와 그 이름에 놓을 grass 종류다(Docs/Design/Terrain 6.8.4절). type이
// null이면 종류를 정하지 않은 이름이고 아무것도 놓지 않는다.
struct TerrainGrassTypeBinding {
    NameKey grass;
    AssetId type;

    friend bool operator==(const TerrainGrassTypeBinding&,
                           const TerrainGrassTypeBinding&) noexcept = default;
};

} // namespace rocks
