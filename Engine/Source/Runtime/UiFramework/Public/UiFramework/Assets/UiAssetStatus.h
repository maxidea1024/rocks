#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// UI가 쓰는 에셋의 읽기 상태다(UiAssetResolver·UiFontSource).
enum class UiAssetStatus : uint8 {
    // 읽는 중이다(그리지 않는다).
    Loading,
    // 쓸 수 있다.
    Ready,
    // 읽지 못했다. 에셋을 읽은 쪽이 원인을 Warning으로 남겼다.
    Failed,
};

} // namespace rocks::ui
