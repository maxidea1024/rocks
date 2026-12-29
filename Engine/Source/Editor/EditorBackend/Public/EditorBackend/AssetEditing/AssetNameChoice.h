#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 새 에셋의 경로를 이미 쓰고 있을 때 하는 일이다(EditorAssetSession::CreateAsset).
enum class AssetNameChoice : uint8 {
    // 복제 이름 규칙의 첫 빈 이름으로 만든다(`NewAsset`, `NewAsset1`…). 숫자로만 된 이름은 비어
    // 있어도 `_2`가 붙는다.
    FirstFree,
    // 준 경로 그대로 만든다. 쓰고 있으면 만들지 않는다. 사용자가 경로를 고른 곳이 쓴다.
    Exact
};

} // namespace rocks::editor
