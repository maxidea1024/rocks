#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// Blackboard 에셋의 타입 hook을 등록한다. 새 에셋(asset-new, 에디터의 만들기)에 자기 Actor key를
// 넣는다(BlackboardData::UpdateSelfKey — Docs/Design/RocksStrata 33.12절 16, UE
// UpdatePersistentKeys). 만들 때 부모를 정했으면 부모 사슬이 그 key를 가지므로 넣지 않는다.
//
// 사용 예(에셋 서비스 초기화 — 등록 handle을 서비스 수명 동안 쥔다):
//   Array<AssetTypeHookRegistration> registrations(allocator);
//   if (auto registered = RegisterBlackboardAssetHooks(table, registrations); !registered) { ... }
//
// table의 소유 스레드에서 부른다. 오류: 이미 등록했으면 AlreadyExists, 할당 실패.
ROCKS_AI_API Result<void>
RegisterBlackboardAssetHooks(AssetTypeHookTable& table,
                             Array<AssetTypeHookRegistration>& out) noexcept;

} // namespace rocks
