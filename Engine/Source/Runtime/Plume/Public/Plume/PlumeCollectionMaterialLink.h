#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 매개변수 컬렉션 레이아웃 항목 하나와 머티리얼 파라미터 컬렉션 이름 하나의 연결이다(Docs/Design/
// Plume/12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md 12.13.4절).
// - entry: 레이아웃 항목 번호다(Float이면 scalar, Color이면 vector와 이어진다).
// - material: 머티리얼 컬렉션의 파라미터 이름이다(접두 없는 이름, 머티리얼을 읽은 Registry의 pool).
// - vector: 머티리얼 vector 파라미터이면 참이다.
//
// 수명: 값 타입이다.
struct PlumeCollectionMaterialLink {
    uint32 entry = 0;
    Name material;
    bool vector = false;
};

} // namespace rocks
