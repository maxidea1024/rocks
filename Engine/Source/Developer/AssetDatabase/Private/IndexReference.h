#pragma once

#include <Object/AssetId.h>

namespace rocks::asset_index_detail {

struct IndexSlot;

// 패키지 하나가 에셋 하나를 가리키는 사실이다. 참조자 해시 테이블의 연결 목록에 직접 들어간다.
struct IndexReference {
    AssetId target{};
    // 그 에셋을 가리키는 의존의 종류를 모은 것이다(DependencyKindBit).
    uint32 kinds = 0;
    IndexSlot* from = nullptr;
    IndexReference* next = nullptr;
    // 이것을 가리키는 포인터의 자리다. 앞을 찾지 않고 목록에서 뺀다.
    IndexReference** link = nullptr;
};

} // namespace rocks::asset_index_detail
