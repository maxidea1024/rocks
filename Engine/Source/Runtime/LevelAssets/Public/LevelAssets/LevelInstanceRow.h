#pragma once

#include <Object/AssetId.h>
#include <Base/Guid.h>
#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>

namespace rocks {

// 레벨 저장이 레벨 인스턴스마다 적는 행이다(Docs/Design/WorldStreaming 3.8절 7·3.10절). 인스턴스
// Actor가 다른 Actor나 socket에 붙어 있으면 등록된 Component가 없는 쿠킹은 자리를 계산할 수
// 없으므로, 편집 World가 있는 저장이 적어 둔다. LevelAsset::embeddedLevels(entity (high, low)
// 순·중복 없음)와 standaloneLevels(entity·레벨·자리 순)의 원소다.
ROCKS_STRUCT()
struct LevelInstanceRow {
    ROCKS_GENERATED_BODY()

    // 레벨 인스턴스 Actor의 저장 entityGuid(레벨 지역 값)다. 배치가 펼친 Actor면 배치의 인스턴스
    // Guid다. 어느 쪽이든 스트리밍 행(StreamingActorDescriptor)의 entity와 같다.
    ROCKS_PROPERTY() Guid entity;
    // 인스턴스가 가리키는 레벨 에셋이다(비지 않는다).
    ROCKS_PROPERTY() AssetId level;
    // 인스턴스 Actor root의 레벨 좌표 Transform이다(cm, 성분별 값). Standalone 인스턴스가 실행 때
    // 레벨을 놓는 자리와 같다. root가 없으면 항등이다.
    ROCKS_PROPERTY() Transform transform;
};

} // namespace rocks
