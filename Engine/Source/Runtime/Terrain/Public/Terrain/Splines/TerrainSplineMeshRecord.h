#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

// TerrainSplineMeshesActor가 가진 메시 하나의 출처다(Docs/Design/Terrain 8.13.5절). 갱신이 이것으로
// 지금 컴포넌트를 찾아 값만 고친다. TerrainTools의 TerrainSplineMeshUpdate만 쓴다.
//
// 사용 예:
//   if (record.source == segmentName && record.number == 3) { ... }   // 그 segment의 넷째 메시
ROCKS_STRUCT()
struct TerrainSplineMeshRecord {
    ROCKS_GENERATED_BODY()

    // 만든 컴포넌트다. 점의 메시면 StaticMeshComponent, segment의 메시면 SplineMeshComponent다.
    // 수명은 Actor의 컴포넌트 목록이 갖는다. 밖에서 지웠으면 가리키는 것이 없다.
    ROCKS_PROPERTY()
    WeakObjectRef<StaticMeshComponent> component;

    // 만든 점이나 segment 객체의 이름이다. 한 spline component 안에서 겹치지 않는다.
    ROCKS_PROPERTY()
    Name source;

    // 그 segment 안의 번호다. 점이면 0이다.
    ROCKS_PROPERTY()
    int32 number = 0;

    // 컴포넌트에 넣은 값의 해시다. 같으면 다시 쓰지 않는다.
    ROCKS_PROPERTY()
    ContentHash key;
};

} // namespace rocks
