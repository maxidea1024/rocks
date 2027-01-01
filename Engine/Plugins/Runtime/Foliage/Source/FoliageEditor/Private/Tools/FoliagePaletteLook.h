#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks {

// 팔레트의 보기 설정이다(Docs/Design/Foliage 11.9절). 사용자마다 저장한다.
struct FoliagePaletteLook {
    // UE의 처음 크기다.
    static constexpr float DefaultThumbnailScale = 0.3f;
    // 썸네일 한 변의 범위다.
    static constexpr float MinThumbnailSide = 32.0f;
    static constexpr float MaxThumbnailSide = 128.0f;
    // 이보다 작으면 썸네일 위에 상자와 수를 두지 않는다.
    static constexpr float MinOverlayScale = 0.2f;
    // 세부 정보가 차지하는 몫의 범위다.
    static constexpr float MinDetailsShare = 0.1f;
    static constexpr float MaxDetailsShare = 0.9f;
    static constexpr float DefaultDetailsShare = 0.5f;

    // 참이면 목록, 거짓이면 썸네일이다.
    bool showsList = false;
    // 0–1이다. 0이 가장 작은 썸네일이다.
    float thumbnailScale = DefaultThumbnailScale;
    bool showsToolTips = true;
    // 고른 타입의 세부 정보를 펼쳤는지와, 팔레트와 나눈 높이에서 그 몫이다.
    bool showsDetails = true;
    float detailsShare = DefaultDetailsShare;

    bool operator==(const FoliagePaletteLook&) const noexcept = default;

    float ThumbnailSide() const noexcept {
        return math::Lerp(MinThumbnailSide, MaxThumbnailSide, thumbnailScale);
    }
    bool HasOverlays() const noexcept {
        return thumbnailScale >= MinOverlayScale;
    }

    // 범위로 자른 값이다. 유한하지 않은 값은 기본값이 된다.
    FoliagePaletteLook Clamped() const noexcept {
        FoliagePaletteLook look = *this;
        look.thumbnailScale = math::IsFinite(thumbnailScale)
                                  ? math::Clamp(thumbnailScale, 0.0f, 1.0f)
                                  : DefaultThumbnailScale;
        look.detailsShare = math::IsFinite(detailsShare)
                                ? math::Clamp(detailsShare, MinDetailsShare, MaxDetailsShare)
                                : DefaultDetailsShare;
        return look;
    }
};

} // namespace rocks
