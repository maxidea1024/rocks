#pragma once

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>

// 결과에 닿는 노드의 모음이다(Docs/Design/MaterialEditor 15.4절 — Translator::CollectReachedNodes가
// 채우고 ListParameters가 읽는다).
namespace rocks::material::detail {

struct ReachedNodes {
    explicit ReachedNodes(Allocator& allocator) noexcept : nodes(allocator) {
    }

    // 닿는 노드(펼친 id)다. 값이 참이면 그 노드 안으로 펼치지 못한 것도 모두 닿는 것으로
    // 본다(구성이 틀린 레이어 노드 — 무엇이 닿을지 정할 수 없고, 고칠 곳을 찾을 수 있어야 한다).
    HashMap<Guid, bool> nodes;
    // 접힌 그래프를 풀지 못했다. 그래프가 이어지지 않으므로 모든 노드를 닿는 것으로 본다.
    bool isUnknown = false;
};

} // namespace rocks::material::detail
