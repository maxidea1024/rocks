#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// prefab 본문에 어떤 노드 타입이 있으면 prefab 패키지가 내는 색인 태그 하나다. 태그 hook은 본문의
// 값을 읽지 않으므로(타입만 안다) 값은 고정이다. 예: 스플라인 메시가 있는 prefab은 그 prefab의
// 머티리얼을 스플라인 메시용으로도 쿠킹하게 한다(Docs/Design/Renderer 56.8절). 레벨은 노드의 값까지
// 보는 LevelNodeTagsHook을 쓴다.
struct PrefabNodeTag {
    StringView key;
    StringView value;
};

// prefab 태그 hook이 노드 타입의 태그를 찾는 타입별 확장 종류다(AssetTypeHooks::extensionKind).
// 확장 값은 const PrefabNodeTag*다.
inline constexpr Guid PrefabNodeTagExtension{0x5052464e54414745ull, 0x5850303101ull};

// 노드 타입 nodeType의 태그를 table에 등록한다(노드 타입 모듈의 편집기 쪽이 부른다). 하위 타입
// 노드에도 쓰인다(가장 가까운 등록 하나). tag와 그 글은 등록보다 오래 산다(상수로 둔다).
//
// 사용 예:
//   constexpr PrefabNodeTag Tag{"MeshVertexInputType", "SplineMesh"};
//   auto registered = RegisterPrefabNodeTag(table, GeneratedType<SplineMeshComponent>::Id(), Tag);
//
// 오류: 0 nodeType·빈 key InvalidArgument, AssetTypeHookTable::Register의 오류(같은 타입 두 번
// AlreadyExists 등). 태그의 형식 오류는 prefab 저장이 낸다(AssetTagSink::Add).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabNodeTag(AssetTypeHookTable& table, TypeId nodeType,
                      const PrefabNodeTag& tag) noexcept;

} // namespace rocks
