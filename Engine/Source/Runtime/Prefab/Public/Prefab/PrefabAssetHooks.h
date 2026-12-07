#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Result.h>

// PrefabAsset의 에셋 hook이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절): 값 graph 대표
// 표지, 본문 타입 태그, 복제(자기 참조 바꾸기).
namespace rocks {

// 본문 노드 타입마다 하나씩 다는 태그 키다(값 = 타입 Guid 표준 문자열 — LevelPackage 4.1절
// Level.BodyType과 같은 꼴, PF8 cookKey 입력).
inline constexpr char PrefabBodyTypeTagKey[] = "Prefab.BodyType";

// PrefabAsset hook을 table에 등록한다(편집기·쿠커가 부른다): valueGraphRepresentative(프리팹
// 패키지 안 객체 경로를 가리키는 Soft 값 거부 — 레벨과 같다), 태그(bodyTypes 행마다
// PrefabBodyTypeTagKey), 복제(본문 Soft 값이 원본 자신을 가리키면 사본 id로 바꿔 다시 인코딩 —
// NodeGuid는 원본 그대로). 쿠킹 거부는 PrefabEditor의 쿠킹 처리기가 한다.
//
// 사용 예:
//   auto hooks = RegisterPrefabAssetHooks(table);
//   if (!hooks) { return Result<void>::Failure(hooks.Error()); }
//   registration = Move(hooks.Value());   // 표를 쓰는 동안 쥔다
//
// 오류: AssetTypeHookTable::Register의 오류(같은 타입 두 번 AlreadyExists 등).
ROCKS_PREFAB_API Result<AssetTypeHookRegistration>
RegisterPrefabAssetHooks(AssetTypeHookTable& table) noexcept;

} // namespace rocks
