#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 레벨 본문 노드(Actor·Component)가 레벨 패키지의 색인 태그를 내는 hook이다(Docs/Design/Terrain
// 3.10.4절 TN4d). UE에서 Actor가 태그를 내는 것은 외부 패키지 Actor뿐이고(AActor::
// GetAssetRegistryTags), 레벨 하나로 모으는 것은 Rocks 방식이다.
//
// 레벨 태그 hook은 LevelAsset 필드만 보고 노드는 bulk 안에 있으므로, 레벨 저장이 노드에서 태그를
// 모아 LevelAsset::nodeTags에 두고 태그 hook이 그대로 낸다. 예: 지형은 그릴 조합
// 머티리얼마다 파생 에셋 태그를 내 쿠킹이 그 조합을 레벨과 함께 싣는다.
//
// 스레드: 편집기 패키지 집합의 소유 스레드 전용이다.
namespace rocks {

// 레벨 자체 태그의 예약 접두사다(Level.Objects 등 — 노드 태그 키에 쓸 수 없다).
inline constexpr StringView LevelReservedTagPrefix = "Level.";
// prefab 자체 태그의 예약 접두사다(Prefab.BodyType 등). 쿠킹 키가 읽는다.
inline constexpr StringView PrefabReservedTagPrefix = "Prefab.";

// 노드 태그 수집 hook이다(LevelNodeTagsExtension의 확장 값).
struct LevelNodeTagsHook {
    // node(등록한 타입이나 그 하위 타입의 본문 노드)의 태그를 sink에 더한다. 값이 에셋이면
    // AddAsset을 쓴다. 순서·중복은 자유다(sink가 정렬하고 합친다). 오류는 그대로 저장이나 쿠킹의
    // 오류가 된다.
    //
    // 저장은 World Registry로, 스트리밍 레벨의 쿠킹은 본문을 해석한 임시 Registry로 부른다(World가
    // 없다). 그래서 저장하는 필드와 registry만 읽는다. Component의 Actor는 GetOwner()가 아니라
    // registry.GetOuter로 찾는다. 두 번이 같은 파생 에셋을 내야 셀이 그 에셋을 함께 읽는다.
    Result<void> (*collect)(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle node, LevelNodeTagSink& sink) noexcept = nullptr;
};

// 레벨 저장이 노드 타입의 태그 hook을 찾는 타입별 확장 종류다(AssetTypeHooks::extensionKind).
// 확장 값은 const LevelNodeTagsHook*다.
inline constexpr Guid LevelNodeTagsExtension{0x4c4e4f4445544147ull, 0x544e346401ull};

// 노드 타입 nodeType의 태그 수집 hook을 table에 등록한다(노드 타입 모듈의 편집기 쪽이 부른다).
// hook은 등록보다 오래 산다(상수로 둔다). 하위 타입 노드에도 쓰인다(가장 가까운 등록 하나 — 하위
// 타입을 따로 등록하면 그것만 부른다).
//
// 사용 예:
//   constexpr LevelNodeTagsHook Hook{&CollectTags};
//   auto tags = RegisterLevelNodeTags(table, GeneratedType<TerrainComponent>::Id(), Hook);
//
// 오류: 0 nodeType·collect null InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입 두
// 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelNodeTags(AssetTypeHookTable& table, TypeId nodeType,
                      const LevelNodeTagsHook& hook) noexcept;

// nodes(본문 인코딩이 낸 노드)마다 타입 사슬에서 가장 가까운 태그 hook을 불러 sink에 모은다. hook이
// 없는 노드는 건너뛴다. 레벨 저장과 스트리밍 레벨의 쿠킹이 부른다.
//
// 사용 예:
//   LevelNodeTagSink tags(allocator);
//   auto done = CollectLevelNodeTags(allocator, *set.Hooks(), world.Objects(), world.Access(),
//                                    encoded.nodes.View(), tags);
//
// 오류: 키가 LevelReservedTagPrefix·PrefabReservedTagPrefix·AssetBundleTagPrefix로 시작하거나
// LevelLightingDataTagKey나 LevelHlodDataTagKey임 InvalidArgument(레벨·패키지 저장이 내는 태그와
// 섞인다), hook·타입 조회 오류(모두 Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelNodeTags(Allocator& allocator, const AssetTypeHookTable& table,
                     ObjectRegistry& registry, const ObjectAccessContext& access,
                     Span<const ObjectHandle> nodes, LevelNodeTagSink& sink) noexcept;

} // namespace rocks
