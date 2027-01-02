#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCollectionStore.h>

namespace rocks {

class PlumeParameterCollection;

// World 없는 호스트(시험·도구)가 쓸 기본 저장소를 만든다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.3절). collections·assets는 형식 컬렉션 표 차례이고 수가
// 같아야 한다. 저장소마다 컬렉션 기본값에 기본 인스턴스(defaultInstance)의 override를 입힌다.
// 포트 실행 객체는 채우지 않는다 — DataPort 매개변수가 있으면 Unsupported이고, 포트가 있는 시험은
// EnginePlume 장면을 쓴다. 기본 인스턴스는 registry에서 access로 읽는다(null이면 컬렉션 기본값만).
//
// 사용 예:
//   Array<SharedPtr<PlumeCollectionStore>> stores(allocator);
//   const PlumeParameterCollection* collections[] = {&wind};
//   const AssetId assets[] = {windId};
//   if (auto made = PlumeMakeCollectionStores(allocator, collections, assets, registry, access,
//                                             names, stores); !made) { ... }
//
// 오류: 수가 다르거나 null 원소 InvalidArgument, DataPort 매개변수 Unsupported, 잘못된 컬렉션
// CorruptData(PlumeCollectionLayout::Make), 기본 인스턴스를 읽지 못함(그 오류), OutOfMemory.
// 실패하면 out은 비어 있다.
ROCKS_PLUME_API Result<void> PlumeMakeCollectionStores(
    Allocator& allocator, Span<const PlumeParameterCollection* const> collections,
    Span<const AssetId> assets, ObjectRegistry& registry, const ObjectAccessContext& access,
    NamePool& names, Array<SharedPtr<PlumeCollectionStore>>& out) noexcept;

} // namespace rocks
