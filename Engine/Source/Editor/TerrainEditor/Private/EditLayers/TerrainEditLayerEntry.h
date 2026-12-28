#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// edit layer 목록의 한 줄이다(Docs/Design/Terrain 8.11.2절).
struct TerrainEditLayerEntry {
    Guid layer{};
    // TerrainEditLayer 객체다.
    ObjectHandle object{};
    Name name{};
    // name의 글자다. 이름이 없으면 비어 있다.
    String nameText{TerrainAllocator()};
    // 종류와 그 표시 이름이다.
    TypeId kind{};
    Text kindName;
    bool isVisible = true;
    bool isLocked = false;
    // 높이와 칠을 지형에 저장하는 종류인지다. 아니면 지울 자료가 없다.
    bool storesData = false;
    // 스크립트 brush를 받는 종류인지다(18.3절).
    bool acceptsBrushes = false;
    // 지금 대상의 알파다. 대상이 Visibility면 비어 있다.
    Optional<float> alpha;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
