#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "PlumeCookCollectionAsset.h"
#include "PlumeCookCollectionPort.h"

// 쿠킹 컬렉션 찾기가 찾은 컬렉션의 기록이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.6절·12.11.9절). 시스템 쿠킹이 찾기를 없앤 뒤에도
// parameterCollections를 채우고 컬렉션 포트 객체를 검사하도록 옮겨 둔다.
namespace rocks {

struct PlumeCookCollectionUse {
    explicit PlumeCookCollectionUse(Allocator& allocator) noexcept
        : assets(allocator), ports(allocator) {
    }

    Array<PlumeCookCollectionAsset> assets;
    Array<PlumeCookCollectionPort> ports;
};

} // namespace rocks
