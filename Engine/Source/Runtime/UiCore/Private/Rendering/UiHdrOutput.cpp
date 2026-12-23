#include <Core/Math/MathUtility.h>
#include <UiCore/Rendering/UiHdrOutput.h>

// HDR 창 출력 설정이다(Docs/Design/Renderer 51.8.17절).
namespace rocks::ui {

Result<UiHdrOutputSettings> NormalizeUiHdrOutput(const UiHdrOutputSettings& settings) noexcept {
    if (!settings.enabled) {
        return Result<UiHdrOutputSettings>::Success(UiHdrOutputSettings{});
    }

    const bool known = settings.encoding < UiHdrEncoding::Count &&
                       settings.transfer < UiHdrTransfer::Count &&
                       settings.blend < UiHdrBlend::Count;
    const bool finite = math::IsFinite(settings.paperWhiteNits) &&
                        math::IsFinite(settings.uiNits) && math::IsFinite(settings.uiLevel);
    if (!known || !finite || settings.paperWhiteNits <= 0.0f || settings.uiNits <= 0.0f ||
        settings.uiLevel < 0.0f) {
        return Result<UiHdrOutputSettings>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<UiHdrOutputSettings>::Success(settings);
}

} // namespace rocks::ui
