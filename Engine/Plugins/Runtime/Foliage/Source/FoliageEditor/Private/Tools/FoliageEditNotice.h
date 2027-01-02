#pragma once

#include <Base/Types.h>

namespace rocks {

// 식생 도구가 사람에게 알릴 까닭이다(Docs/Design/Foliage 11.7절). 문구는 FoliageEditNoticeText가
// 만든다.
enum class FoliageEditNoticeKind : uint8 {
    // 켜진 타입이 없다.
    NoTypes,
    // 켜진 타입을 아직 읽는 중이라 하나도 놓지 못했다.
    TypesNotReady,
    // 켜진 타입의 값이나 메시가 틀려 쓸 수 없다.
    TypesBroken,
    // 붓이 너무 커서 다 칠하지 못했다.
    BrushTooLarge,
    // 레벨이 읽기 전용이라 count개를 바꾸지 못했다.
    ReadOnlyLevel,
    // 레벨이 읽기 전용이라 팔레트와 놓인 액터를 고칠 수 없다.
    LevelLocked,
    // 누른 메시를 아직 읽는 중이라 정점 색이나 삼각형을 보지 못했다.
    MeshNotReady,
    // 누른 메시에 충돌이 없어 칠할 수 없다.
    NoCollision,
    // 누른 액터에 채울 면이 없다.
    NothingToFill,
    // 채울 수가 한도를 넘는다.
    FillTooMany,
    // count개의 아래에서 면을 찾지 못했다.
    SnapMissed,
    // 타입을 읽지 못해 count개를 붙이지 못했다.
    SnapWaiting,
    // 틀린 식생이 없다.
    NoInvalid,
    // count개는 틀렸는지 알 수 없었다.
    InvalidUndecided,
    // 새 타입의 에셋을 만들지 못했다. 자세한 까닭은 로그에 있다.
    TypeNotCreated,
    // spawner 에셋을 만들지 못했다.
    SpawnerNotCreated,
    // 편집에 실패했다. 자세한 까닭은 로그에 있다.
    EditFailed
};

struct FoliageEditNotice {
    FoliageEditNoticeKind kind = FoliageEditNoticeKind::EditFailed;
    // 수를 말하는 알림에만 있다.
    usize count = 0;
};

} // namespace rocks
