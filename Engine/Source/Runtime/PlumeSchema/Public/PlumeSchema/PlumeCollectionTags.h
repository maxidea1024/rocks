#pragma once

#include <Core/Text/StringView.h>

// 매개변수 컬렉션의 저장 태그 키다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.3절). 태그 hook(PlumeSchema)이 내고 시스템 쿠킹
// 처리기와 쿠킹 컬렉션 찾기(PlumeCook)가 색인에서 읽는다.
// - PlumeCollectionNamespace: 컬렉션의 namespace(ASCII 소문자 — 찾기가 대소문자를 무시한다).
//   namespace가 비면 내지 않는다.
// - PlumeCollectionRead: 시스템·스크립트 패키지가 읽을 수 있는 namespace(ASCII 소문자, 값마다 태그
//   하나 — 겹치면 한 번).
// - PlumeCollectionReadVersion: 시스템·스크립트 hook이 읽기를 남겼다는 표지(값
//   PlumeCollectionReadVersionValue — 읽기가 없어도 늘 낸다). 표지가 없으면 PU11a1 전에 저장된
//   에셋이다(진단이 다시 저장하라고 알린다).
namespace rocks {

inline constexpr StringView PlumeCollectionNamespaceTagKey = "PlumeCollectionNamespace";
inline constexpr StringView PlumeCollectionReadTagKey = "PlumeCollectionRead";
inline constexpr StringView PlumeCollectionReadVersionTagKey = "PlumeCollectionReadVersion";
inline constexpr StringView PlumeCollectionReadVersionValue = "1";

} // namespace rocks
