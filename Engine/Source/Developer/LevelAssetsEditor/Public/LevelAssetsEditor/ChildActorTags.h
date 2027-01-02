#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// nodes 가운데 ChildActorComponent마다 그 자식 클래스나 클래스가 선언한 컴포넌트에 색인 태그 hook을
// 가진 타입이 있는지 보고, 있으면 클래스마다 Warning을 하나 남긴다(Docs/Design/EngineRuntime
// 47.12절 "한계"). 자식은 저장하지 않아 태그 hook이 그 컴포넌트를 보지 못하고, 태그가 이끄는 쿠킹
// 데이터(스플라인 메시나 지형의 머티리얼)가 빠질 수 있다. 다른 타입의 노드는 건너뛴다.
//
// extensionKind는 찾을 hook의 종류다(레벨은 LevelNodeTagsExtension, prefab은
// PrefabNodeTagExtension).
//
// 사용 예:
//   auto checked = WarnUntaggedChildActors(allocator, table, registry, access, nodes,
//                                          LevelNodeTagsExtension);
//
// 스레드: registry의 소유 스레드다. 오류: 노드나 타입을 읽지 못한 오류, 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
WarnUntaggedChildActors(Allocator& allocator, const AssetTypeHookTable& table,
                        ObjectRegistry& registry, const ObjectAccessContext& access,
                        Span<const ObjectHandle> nodes, const Guid& extensionKind) noexcept;

} // namespace rocks
