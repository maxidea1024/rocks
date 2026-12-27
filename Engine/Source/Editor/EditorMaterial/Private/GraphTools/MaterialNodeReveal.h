#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 이미 열린 머티리얼 편집기 창에서 에셋의 노드를 고르고 보인다(Docs/Design/MaterialEditor 15.9절).
// 그 에셋의 창이 없거나 노드가 없으면 거짓이다. 다른 창의 노드로 가는 쪽이 편집기를 연 다음에
// 부른다.
using MaterialNodeReveal = Delegate<bool(AssetId asset, Guid node)>;

} // namespace rocks::editor
