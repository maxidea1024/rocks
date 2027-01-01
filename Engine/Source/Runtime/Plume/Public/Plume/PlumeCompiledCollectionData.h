#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

// 시스템 컴파일 결과가 읽는 매개변수 컬렉션 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.7절 — ParameterLayouts 구역의 컬렉션 표, UE
// FNiagaraVMExecutableData::ParameterCollectionPaths). 런타임은 이 표 차례로 PlumeSystem::
// parameterCollections의 자산을 쓴다(PU11a2).
// - asset: 컬렉션 자산 id다(null 아님, 표 안에서 겹치지 않음).
// - collectionNamespace: 컬렉션 namespace다(NPC. 없이, '.' 없음 — ASCII 대소문자 무시로 겹치지
//   않음).
//
// 사용 예:
//   const PlumeCompiledCollectionData& collection = data.collections[parameter.collection];
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledCollectionData {
    explicit PlumeCompiledCollectionData(Allocator& allocator) noexcept
        : collectionNamespace(allocator) {
    }

    AssetId asset;
    String collectionNamespace;
};

} // namespace rocks
