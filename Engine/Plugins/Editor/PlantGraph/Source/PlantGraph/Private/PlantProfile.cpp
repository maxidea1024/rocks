// 줄기 단면 에셋(Docs/Design/Foliage 20.2절).
#include <Base/Compiler.h>
#include <PlantGraph/PlantProfile.h>

namespace rocks {

namespace {

// 새 모양의 값의 수다.
constexpr usize NewProfileRadii = 16;

} // namespace

PlantProfile::PlantProfile([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
    : radii(allocator)
#endif
{
#if ROCKS_WITH_EDITOR_DATA
    (void)radii.TryResize(NewProfileRadii);
    for (float& radius : radii) {
        radius = 1.0f;
    }
#endif
}

Result<void> PlantProfile::Validate([[maybe_unused]] const PlantProfile& profile) noexcept {
    bool isValid = true;
#if ROCKS_WITH_EDITOR_DATA
    isValid = profile.radii.Size() >= plant::PlantProfileMinRadii &&
              profile.radii.Size() <= plant::PlantProfileMaxRadii;
    // NaN은 어느 비교에도 들지 않는다.
    for (const float radius : profile.radii) {
        isValid = isValid && radius >= 0.0f && radius <= plant::PlantProfileMaxRadius;
    }
#endif
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
