// modifier area 이름 규칙(Docs/Design/Navigation 2.7.1절 — NavModifierVolume·nav 관여 컴포넌트
// 공용).
#include <Navigation/NavModifierAreas.h>

namespace rocks {

Result<NavModifierAreas> ResolveNavModifierAreas(const NavAreaTable& areas, Name area,
                                                 Name areaToReplace) noexcept {
    NavModifierAreas resolved;
    const int areaIndex = area.IsNone() ? static_cast<int>(NavAreaNull) : areas.Find(area);
    const int replaceIndex = areaToReplace.IsNone() ? NavNoReplaceArea : areas.Find(areaToReplace);
    if (areaIndex < 0 || (!areaToReplace.IsNone() && replaceIndex < 0)) {
        return Result<NavModifierAreas>::Failure(ErrorCode::NotFound);
    }

    if (replaceIndex == static_cast<int>(NavAreaNull) ||
        replaceIndex == static_cast<int>(NavAreaLowHeight)) {
        return Result<NavModifierAreas>::Failure(ErrorCode::InvalidArgument);
    }

    resolved.area = static_cast<uint8>(areaIndex);
    resolved.replaceArea = replaceIndex;
    resolved.emits =
        !(areaIndex == static_cast<int>(NavAreaDefault) && replaceIndex == NavNoReplaceArea);
    return Result<NavModifierAreas>::Success(resolved);
}

} // namespace rocks
