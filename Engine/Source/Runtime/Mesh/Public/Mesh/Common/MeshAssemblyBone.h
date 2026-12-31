#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

// 조립 메시의 붙임이 따라가는 본이다(Docs/Design/Polyte 11.2절, UE FNaniteAssemblyBoneInfluence).
namespace rocks {

// 본 하나의 영향이다. 본은 번호가 아니라 이름으로 적는다: 스켈레톤을 다시 임포트해 번호가 바뀌어도
// 가지가 다른 본에 붙지 않는다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshAssemblyBone {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    // 0보다 작지 않다. 붙임마다의 합은 0보다 커야 하고 1이 아니어도 된다(쿠킹이 맞춘다).
    ROCKS_PROPERTY() float weight = 1.0f;
};

} // namespace rocks
