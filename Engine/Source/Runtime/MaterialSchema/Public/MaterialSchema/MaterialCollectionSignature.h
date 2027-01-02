#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <MaterialSchema/MaterialCollectionEntry.h>

namespace rocks::material {

// 머티리얼 하나가 참조할 수 있는 파라미터 컬렉션 수다(Docs/Design/MaterialSystem 9.7절 — UE
// MaxNumParameterCollectionsPerMaterial, RE/Public/ParameterCollection.h:13–18).
inline constexpr uint32 MaxMaterialCollections = 2;

// 파라미터 컬렉션 layout의 서명이다(같은 문서 9.9절 — UE UMaterialParameterCollection::StateId의
// 몫). 서명이 같으면 같은 자리에 같은 파라미터가 있다. 쿠킹한 머티리얼이 읽는 자리와 지금 값의
// 자리가 맞는지 견줄 때 쓴다. 이름과 기본값은 들어가지 않는다.
//
// entries는 펼친 항목 전부(FlattenedParameterCollection::entries 순), vectors는 float4 수다.
//
// 사용 예:
//   const ContentHash now = MaterialCollectionSignature(flat.entries.View(), flat.vectors.Size());
//   if (!(now == artifact.collectionLayouts[index])) { ... 머티리얼을 다시 쿠킹해야 한다 ... }
ROCKS_MATERIALSCHEMA_API ContentHash
MaterialCollectionSignature(Span<const MaterialCollectionEntry> entries, usize vectors) noexcept;

} // namespace rocks::material
