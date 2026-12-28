#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssue.h>

namespace rocks {

// spline 메시 갱신 한 번(TerrainSplineMeshUpdate::Process)의 결과다. 바뀐 것이 없으면 수가 모두
// 0이고 modifiedActors가 비어 있다.
struct TerrainSplineMeshOutcome {
    // 만들고, 값을 고치고, 없앤 컴포넌트 수다.
    uint32 added = 0;
    uint32 changed = 0;
    uint32 removed = 0;
    // 값이나 컴포넌트가 바뀐, 지금 있는 Actor다. 새로 만든 것도 든다. 없앤 것은 들지 않는다.
    // 에디터가 그 패키지를 저장할 것으로 표시한다.
    Array<ObjectHandle> modifiedActors{TerrainAllocator()};
    // 처음 만난 순서고 같은 것은 한 번이다.
    Array<TerrainSplineMeshIssue> issues{TerrainAllocator()};
    // 읽는 중인 메시가 있어 다 읽은 뒤 다시 불러야 하는지다.
    bool isWaiting = false;
};

} // namespace rocks
