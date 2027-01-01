#pragma once

#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class RenderMaterialTable;

// 반투명 묶음이 HZB 가림 판정 결과를 읽게 하는 값이다(Docs/Design/Renderer 27.10절 —
// AppendTranslucentBatches). 비우면 묶음을 늘 그린다.
//
// 사용 예:
//   const DrawRows candidates = result.MeshRows();
//   auto skipped = AppendTranslucentBatches(scene, gpuScene, rows, MeshPass::Translucent, camera,
//                                           limit, scratch, indices, batches, &entries, 0,
//                                           &particles, false, terrain,
//                                           TranslucentCullInputs{&candidates, &materials});
struct TranslucentCullInputs {
    // 판정 후보를 세는 행이다. 그리는 행 목록에서 몇 행을 뺀 같은 순서의 목록이다. 여기 없는 행은
    // 판정하지 않는다. 가리키는 값은 부르는 동안만 읽는다.
    const DrawRows* candidateRows = nullptr;
    // 깊이를 보지 않는 머티리얼을 찾는 표다. candidateRows가 있으면 있어야 한다.
    const RenderMaterialTable* materials = nullptr;
};

} // namespace rocks::render
