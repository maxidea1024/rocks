#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 버전을 가진 자산 데이터(이미터 버전·스크립트 버전)의 번호다(Docs/Design/Plume/04-AssetModel.ko.md
// 4.11.2절, UE FNiagaraAssetVersion). 순서는 (major, minor)이고 id는 사용처가 고정하는
// 열쇠다(번호를 바꿔도 참조가 따라간다).
ROCKS_STRUCT()
struct PlumeAssetVersion {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 major = 1;
    ROCKS_PROPERTY() int32 minor = 0;
    ROCKS_PROPERTY() Guid id;
    // 버전 고르기 목록에 보일지다(UE bIsVisibleInVersionSelector 기본 참).
    ROCKS_PROPERTY() bool visibleInVersionSelector = true;
};

} // namespace rocks
