#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

// Inspector에서 패치의 "Edit Layer"에 고를 layer들이다(Docs/Design/Terrain 15.11절). 값은 layer의
// GUID 글(36자)이고 보이는 글은 layer의 이름이다.
//
// 사용 예(InspectorFieldOptions의 list와 label):
//   TerrainPatchLayerChoices choices;
//   choices.patches = ...;               // 보이는 패치들
//   choices.Read(world, out);            // 목록을 펼칠 때마다
//   choices.Describe(world, guid, name); // "Patches"나 "Layer Not Found"
//
// 게임 스레드 전용이다. 부르는 동안 패치나 지형을 빌리고 있지 않아야 한다.
class TerrainPatchLayerChoices final {
public:
    // patches가 모두 가리키는 지형의 패치 layer를 out 뒤에 더한다(지형의 차례). 지형이 서로
    // 다르거나 찾지 못한 패치가 있으면 더하지 않는다. 오류: 패치나 지형을 읽지 못함, 할당 실패.
    Result<void> Read(World& world, Array<String>& out) const noexcept;

    // GUID 글 layer의 이름이다. patches가 가리키는 지형에 그 패치 layer가 없으면 "Layer Not
    // Found"다. 오류: Read와 같다.
    Result<void> Describe(World& world, StringView layer, String& out) const noexcept;

    Array<ObjectHandle> patches{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
