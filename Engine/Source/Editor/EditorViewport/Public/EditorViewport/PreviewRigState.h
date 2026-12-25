#pragma once

namespace rocks::editor {

// 미리보기 viewport에서 바꾸는 조명 상태다(Docs/Design/RocksStrata 48.4절 4). 고른
// AssetPreviewProfile의 같은 이름 값이다. 각은 도다.
struct PreviewRigState {
    double lightPitch = 0.0;
    double lightYaw = 0.0;
    double skyRotation = 0.0;
    bool showEnvironment = true;
    bool showFloor = true;
};

} // namespace rocks::editor
