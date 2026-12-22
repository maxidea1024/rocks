#pragma once

#include "ExtractState.h"

namespace rocks::bake_extract {

// component를 state.meshComponents에 넣는다. 메시 에셋을 처음 쓰면 state.meshes에도 넣고, 메시 단위
// 진단의 object가 될 사용자를 갱신한다. 하늘 전용 컴포넌트는 굽는 컴포넌트를 모두 넣은 뒤에
// 넣는다(진단의 object는 굽는 사용자가 먼저다).
Result<void> AddMeshComponent(ExtractState& state, const AssetId& mesh,
                              MeshComponent&& component) noexcept;

} // namespace rocks::bake_extract
