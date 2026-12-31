#pragma once

#include <AssetRuntime/PackageFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// package를 kind와 excludedObjects로 WritePackage하면 생길 Hard 의존(EditorOnly 의존 제외)의
// AssetId를 GuidLess 순으로 out에 담는다(out은 먼저 비운다). byte는 만들지 않는다
// (Docs/Design/AssetSystem/10-Cooker/10.6-ExcludedObjects.ko.md 10.6.3절).
//
// export 집합은 WritePackage와 같은 계산이고, 그래프 저장은 참조만(referencesOnly, baseline None)
// 돈다. 프로파일 값 치환(PerPlatform)은 하지 않는다(기본값의 참조다 — 프로파일 값에만 있는 참조는
// 담기지 않는다).
//
// 용도: 저장 태그 hook이 "쿠킹에서 빠질 객체만 참조하는 의존"을 미리 계산한다(빼기 전 결과와
// 뺀 뒤 결과의 차이). 쿠킹 대상은 처리기보다 먼저 저장한 의존으로 모이기 때문이다.
//
// 사용 예:
//   Array<AssetId> all(allocator), kept(allocator);
//   CollectPackageHardDependencies(allocator, registry, access, package, PackageKind::Cooked, {},
//   all); CollectPackageHardDependencies(allocator, registry, access, package, PackageKind::Cooked,
//                                  excluded, kept);   // all에만 있는 id가 빠질 의존이다
//
// 오류: WritePackage와 같다(종류·옵션 위반과 뺄 객체 검사 InvalidArgument, 에디터 데이터 없는
// 빌드의 Editor Unsupported, 그래프 저장 오류, 할당 실패). 스레드: Registry 소유 스레드 전용이다.
ROCKS_ASSETRUNTIME_API Result<void>
CollectPackageHardDependencies(Allocator& allocator, ObjectRegistry& registry,
                               const ObjectAccessContext& access, ObjectHandle package,
                               PackageKind kind, Span<const ObjectHandle> excludedObjects,
                               Array<AssetId>& out) noexcept;

} // namespace rocks
