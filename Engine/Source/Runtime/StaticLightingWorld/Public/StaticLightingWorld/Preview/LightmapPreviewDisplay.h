#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

// 렌더 장면이 미리보기를 어떻게 쓰고 있는지다(LightmapPreview::Display). 진행 알림이 읽는다.
struct LightmapPreviewDisplay {
    // 지금 화면이 미리보기의 라이트맵과 볼륨을 쓴다.
    bool isShown = false;
    // 닿는 Static 광원이 아직 동적으로 그려져 굽지 않은 것으로 남은 항목 수다.
    uint32 blockedEntries = 0;
    // None이 아니면 텍스처를 만들지 못해 이 미리보기를 켤 수 없다.
    ErrorCode error = ErrorCode::None;

    bool operator==(const LightmapPreviewDisplay&) const noexcept = default;
};

} // namespace rocks
