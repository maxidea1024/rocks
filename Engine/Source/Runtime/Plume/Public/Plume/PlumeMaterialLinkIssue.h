#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 머티리얼 컬렉션 연결을 만들며 만난 어긋남의 종류다(12.13.4·12.13.5절).
enum class PlumeMaterialLinkIssueKind : uint8 {
    // Plume 컬렉션에 NPC.<ns>.<이름>이 있지만 타입이 맞지 않는다(scalar ↔ Float, vector ↔ Color).
    TypeMismatch,
    // Plume 컬렉션에 NPC.<ns>.<이름>이 없다.
    Missing,
    // 머티리얼에 같은 이름이 scalar와 vector 둘 다로 있어 하나만 이어졌다.
    BothKinds
};

// 어긋남 하나다. 쿠킹은 이것을 Error·Warning 메시지로 바꾸고, 새로 고침 도구는 건너뛴 이름으로
// 돌려준다.
// - material: 머티리얼 파라미터 이름이다.
// - vector: TypeMismatch·Missing이면 그 머티리얼 파라미터가 vector인가, BothKinds면 이어진 쪽이
//   vector인가다.
// - entry: TypeMismatch의 레이아웃 항목 번호다(그 밖은 −1).
//
// 수명: 값 타입이다.
struct PlumeMaterialLinkIssue {
    PlumeMaterialLinkIssueKind kind = PlumeMaterialLinkIssueKind::Missing;
    Name material;
    bool vector = false;
    int32 entry = -1;
};

} // namespace rocks
