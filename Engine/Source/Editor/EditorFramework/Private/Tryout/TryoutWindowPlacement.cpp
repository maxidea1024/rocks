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

} // namespace rocks::editor
