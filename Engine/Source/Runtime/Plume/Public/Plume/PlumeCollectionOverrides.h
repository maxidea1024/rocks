#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCollectionOverrideIssue.h>
#include <Plume/PlumeCompiledCollectionData.h>

namespace rocks {

// 시스템 override 매개변수 컬렉션 인스턴스(PlumeSystem::parameterCollectionOverrides)를 형식 컬렉션
// 표(collections)에 맞춰 검사하고, 표 차례로 고른 override 인스턴스 AssetId를 out에 둔다(자리마다
// 하나, override가 없으면 빈 id — Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.5·12.12.10절). 시스템 쿠킹과 실행 데이터 만들기가 같이
// 쓴다. 규칙:
//   - 빈 원소(또는 지워진 객체)는 Warning "parameter collection override {Index} is empty" 뒤
//     건너뛴다.
//   - 인스턴스의 collection이 null이면 Error다.
//   - 인스턴스가 자기 패키지의 에셋이 아니면(컬렉션 패키지 안 기본 인스턴스 등) Error다.
//   - 시스템이 읽지 않는 컬렉션의 인스턴스는 Warning "the system does not read parameter
//     collection {Namespace}" 뒤 건너뛴다(out에 넣지 않는다).
//   - 같은 컬렉션의 override가 둘 이상이면 Error "more than one override for parameter collection
//     {Namespace}"다(UE는 첫 것을 고른다).
// 로그는 이 함수가 남긴다(system은 로그의 시스템 이름). issues가 있으면 문제마다 하나를 더한다
// (쿠킹 진단용 — 오류면 그것이 끝 원소다).
//
// 사용 예:
//   Array<AssetId> chosen(allocator);
//   if (auto checked = PlumeCheckCollectionOverrides(registry, access, names,
//                                                    system.parameterCollectionOverrides.View(),
//                                                    compiled.collections.View(), name, chosen,
//                                                    nullptr);
//       !checked) { ... }
//
// 오류: 규칙 오류 InvalidArgument, 객체 읽기 오류(그 오류 — 지워진 객체는 빈 원소), OutOfMemory.
// 실패하면 out은 비어 있다. 스레드: registry 소유 스레드.
ROCKS_PLUME_API Result<void> PlumeCheckCollectionOverrides(
    ObjectRegistry& registry, const ObjectAccessContext& access, NamePool& names,
    Span<const ObjectHandle> overrides, Span<const PlumeCompiledCollectionData> collections,
    StringView system, Array<AssetId>& out, Array<PlumeCollectionOverrideIssue>* issues) noexcept;

} // namespace rocks
