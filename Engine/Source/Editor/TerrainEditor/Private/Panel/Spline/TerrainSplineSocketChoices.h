#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainSplineMeshSource;
class World;

// Inspector에서 segment 끝 하나의 "Socket Name"에 고를 이름들이다(Docs/Design/Terrain 8.13.8절).
// segments 모두의 그 끝 점 메시에 있는 이름만, 첫 segment의 순서로 낸다.
//
// 사용 예(InspectorFieldOptions의 list와 label):
//   TerrainSplineSocketChoices choices;
//   choices.segments = ...;           // 보이는 segment들
//   choices.isEnd = true;
//   choices.Read(world, meshes, out); // 목록을 펼칠 때마다
//   choices.Describe(name, label);    // "Gone (missing)"
//
// 게임 스레드 전용이다. Read는 메시 에셋을 열 수 있는 자리에서 부른다.
class TerrainSplineSocketChoices final {
public:
    // 이름을 out 뒤에 더한다. 메시가 없거나 읽지 못한 점이 하나라도 있으면 낼 이름이 없다: 오류가
    // 아니고, 까닭은 Describe가 적는다. 오류: segment나 점을 읽지 못함, 할당 실패.
    Result<void> Read(World& world, TerrainSplineMeshSource& meshes, Array<String>& out) noexcept;

    // name을 보일 글이다. 마지막 Read가 내지 않은 이름이면 그 까닭을 붙인다. 오류: 할당 실패.
    Result<void> Describe(StringView name, String& out) const noexcept;

    Array<ObjectHandle> segments{TerrainAllocator()};
    bool isEnd = false;

private:
    // 이름을 낼 수 없는 까닭이다. 뒤의 것이 먼저다.
    enum class Gap : uint8 {
        None,
        NoMesh,
        Unread
    };

    // 한 점의 메시와 names_를 맞춘다. 첫 점이면 그대로 담고, 아니면 없는 이름을 뺀다.
    Result<void> Merge(World& world, ObjectHandle point, TerrainSplineMeshSource& meshes,
                       bool isFirst) noexcept;

    Array<Name> names_{TerrainAllocator()};
    Array<String> texts_{TerrainAllocator()};
    Gap gap_ = Gap::None;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
