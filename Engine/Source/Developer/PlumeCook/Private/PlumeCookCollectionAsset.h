#pragma once

#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 쿠킹 컬렉션 찾기가 찾은 컬렉션 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.9절 — 시스템 쿠킹이 parameterCollections를 채운다).
// collection은 컬렉션 대표 객체 handle이고 열린 패키지가 닫힐 때까지(대상 쿠킹 끝) 유효하다.
namespace rocks {

struct PlumeCookCollectionAsset {
    AssetId asset;
    ObjectHandle collection;
};

} // namespace rocks
