#include "TryoutWindowPlacement.h"

#include <Core/Math/MathUtility.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>

namespace rocks::editor {

bool IsTryoutWindowCentered(const TryoutPlaySettings& settings) noexcept {
    return settings.centerNewWindow ||
           (settings.newWindowPosition.x == -1 && settings.newWindowPosition.y == -1);
}

TryoutWindowPlacement PlaceTryoutWindow(const TryoutPlaySettings& settings, const IntRect& work,
                                        const TryoutWindowFrame& frame, bool visible) noexcept {
    const IntVec2 area{work.max.x - work.min.x, work.max.y - work.min.y};
    TryoutWindowPlacement place;
    place.size.x = settings.newWindowWidth > 0 ? settings.newWindowWidth : area.x * 3 / 4;
    place.size.y = settings.newWindowHeight > 0 ? settings.newWindowHeight : area.y * 3 / 4;
    place.position = settings.newWindowPosition;
    if (!IsTryoutWindowCentered(settings) && visible) {
        return place;
    }

    const IntVec2 border{frame.leading.x + frame.trailing.x, frame.leading.y + frame.trailing.y};
    place.size.x = math::Max(math::Min(place.size.x, area.x - border.x), 1);
    place.size.y = math::Max(math::Min(place.size.y, area.y - border.y), 1);
    place.position.x = work.min.x + (area.x - border.x - place.size.x) / 2 + frame.leading.x;
    place.position.y = work.min.y + (area.y - border.y - place.size.y) / 2 + frame.leading.y;
    return place;
}

TryoutWindowPlacement PlaceNextTryoutWindow(IntVec2 size,
                                            const Optional<TryoutWindowPlacement>& previous,
                                            const IntRect& work,
                                            const TryoutWindowFrame& frame) noexcept {
    const IntVec2 area{work.max.x - work.min.x, work.max.y - work.min.y};
    const IntVec2 border{frame.leading.x + frame.trailing.x, frame.leading.y + frame.trailing.y};
    TryoutWindowPlacement place;
    place.size.x = math::Max(math::Min(size.x > 0 ? size.x : area.x * 3 / 4, area.x - border.x), 1);
    place.size.y = math::Max(math::Min(size.y > 0 ? size.y : area.y * 3 / 4, area.y - border.y), 1);
    // 창 둘레까지 센 왼쪽 위다.
    IntVec2 corner = work.min;
    if (previous) {
        corner.x = previous->position.x + previous->size.x + frame.trailing.x;
        corner.y = previous->position.y - frame.leading.y;
        if (corner.x + place.size.x + border.x > work.max.x) {
            corner.x = work.min.x;
            corner.y += previous->size.y + border.y;
        }

        if (corner.y + place.size.y + border.y > work.max.y) {
            corner.y = work.min.y;
        }

        corner.x = math::Max(corner.x, work.min.x);
        corner.y = math::Max(corner.y, work.min.y);
    }

    place.position = {corner.x + frame.leading.x, corner.y + frame.leading.y};
    return place;
}

TryoutWindowPlacement KeepTryoutWindowInside(const TryoutWindowPlacement& place,
                                             const IntRect& work,
                                             const TryoutWindowFrame& frame) noexcept {
    // 게임 화면이 놓일 수 있는 영역이다.
    const IntVec2 low{work.min.x + frame.leading.x, work.min.y + frame.leading.y};
    const IntVec2 high{work.max.x - frame.trailing.x, work.max.y - frame.trailing.y};
    TryoutWindowPlacement kept;
    kept.size.x = math::Max(math::Min(place.size.x, high.x - low.x), 1);
    kept.size.y = math::Max(math::Min(place.size.y, high.y - low.y), 1);
    kept.position.x = math::Max(math::Min(place.position.x, high.x - kept.size.x), low.x);
    kept.position.y = math::Max(math::Min(place.position.y, high.y - kept.size.y), low.y);
    return kept;
}

} // namespace rocks::editor
