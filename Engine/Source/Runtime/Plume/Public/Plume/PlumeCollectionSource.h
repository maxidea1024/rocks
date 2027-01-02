#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 스크립트 입력을 채울 때 컬렉션 저장소 하나에서 읽을 값 byte다(Docs/Design/Plume/
// 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절). 보통 저장소의
// Published()이고, 묶을 때 값이 있으면(반영 전 Set 뒤 묶음) 인스턴스가 가진 그 사본이다.
// 수명: 채우기 호출 동안만 유효하면 된다.
struct PlumeCollectionSource {
    Span<const uint8> bytes;
};

} // namespace rocks
