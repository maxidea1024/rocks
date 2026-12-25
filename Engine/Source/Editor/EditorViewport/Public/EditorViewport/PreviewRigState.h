#pragma once

namespace rocks::editor {

struct AssetPreviewProfile;

// 미리보기 viewport에서 바꾸는 조명 상태다(Docs/Design/RocksStrata 48.4절 4). 고른
// AssetPreviewProfile의 같은 이름 값이다. 각은 도다.
struct PreviewRigState {
    double lightPitch = 0.0;
    double lightYaw = 0.0;
    double skyRotation = 0.0;
    bool showEnvironment = true;
    bool showFloor = true;
    bool postProcessing = true;
};

// 장면이 쓰는 범위로 맞춘 상태다: pitch는 [−90, 90]으로 자르고, yaw는 (−180, 180], 하늘은 [0,
// 360)으로 감는다. 각은 유한해야 한다.
ROCKS_EDITORVIEWPORT_API PreviewRigState NormalizePreviewRig(const PreviewRigState& rig) noexcept;

// 프로필의 조명 상태다(맞춘 값 — 프로필에는 범위 밖의 각도 적을 수 있다).
ROCKS_EDITORVIEWPORT_API PreviewRigState PreviewRigOf(const AssetPreviewProfile& profile) noexcept;

// 프로필에 적으면 같은 값인가다(각을 프로필의 정밀도로 견준다).
ROCKS_EDITORVIEWPORT_API bool IsSamePreviewRig(const PreviewRigState& left,
                                               const PreviewRigState& right) noexcept;

} // namespace rocks::editor
