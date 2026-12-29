#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 레벨에 있는 SkeletalMeshComponent의 슬롯 레이어가 쓰는 슬롯의 이름을 레벨의 색인 태그로 남기는
// hook을 등록한다(Docs/Design/AnimationComposition 13.17.5절, AnimationSlotLayerTagKey). 슬롯의
// 이름을 바꾸거나 지울 때 레벨을 열지 않고 알린다. 레이어가 없는 컴포넌트도 태그 하나를 내므로,
// 컴포넌트가 있는데 태그가 없는 레벨은 이 태그보다 먼저 저장한 것이다. prefab은 내지 않는다.
//
// 등록 handle을 tokens 끝에 더한다. handle은 테이블을 쓰는 동안 쥔다. 등록은 hook 테이블 소유
// 스레드에서 한다.
//
// 사용 예(제품 hook 묶음):
//   if (auto slots = RegisterSkeletalMeshSlotTags(table, tokens); !slots) { return slots; }
//
// 오류: RegisterLevelNodeTags의 오류(같은 테이블에 두 번 AlreadyExists 등), 할당 실패.
ROCKS_MESHCOMPONENTCOOK_API Result<void>
RegisterSkeletalMeshSlotTags(AssetTypeHookTable& table,
                             Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
