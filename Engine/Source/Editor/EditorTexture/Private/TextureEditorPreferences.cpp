#include "TextureEditorPreferences.h"

#include <EditorTexture/TextureEditorSettings.generated.h>

// 텍스처 편집기 사용자 설정이다(Docs/Design/TextureEditor.ko.md 3장 5).
namespace rocks::editor {

namespace {

// 설정 필드의 사용자 층 경로다(TextureEditorSettings의 Settings 지정자·도구 이름과 같다).
constexpr StringView TextureFitTarget = "Editor.TextureEditor.fit";
constexpr StringView TextureSamplingTarget = "Editor.TextureEditor.sampling";
constexpr StringView TextureBackgroundTarget = "Editor.TextureEditor.background";
constexpr StringView TextureDrawBorderTarget = "Editor.TextureEditor.drawBorder";

StringView NameOf(TextureViewFit fit) noexcept {
    switch (fit) {
    case TextureViewFit::Custom:
        return "Custom";
    case TextureViewFit::ScaleToFit:
        return "ScaleToFit";
    case TextureViewFit::ScaleToFill:
        break;
    }

    return "ScaleToFill";
}

StringView NameOf(TextureViewSampling sampling) noexcept {
    return sampling == TextureViewSampling::NearestPoint ? StringView("NearestPoint")
                                                         : StringView("Default");
}

StringView NameOf(TextureViewBackground background) noexcept {
    switch (background) {
    case TextureViewBackground::SolidColor:
        return "SolidColor";
    case TextureViewBackground::Checkered:
        return "Checkered";
    case TextureViewBackground::CheckeredFill:
        break;
    }

    return "CheckeredFill";
}

} // namespace

Result<void> TextureEditorPreferences::SetFit(TextureViewFit fit) noexcept {
    if (Values().fit == fit) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.fit = fit;
        return Result<void>::Success();
    }

    return writer_.Write(TextureFitTarget, NameOf(fit));
}

Result<void> TextureEditorPreferences::SetSampling(TextureViewSampling sampling) noexcept {
    if (Values().sampling == sampling) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.sampling = sampling;
        return Result<void>::Success();
    }

    return writer_.Write(TextureSamplingTarget, NameOf(sampling));
}

Result<void> TextureEditorPreferences::SetBackground(TextureViewBackground background) noexcept {
    if (Values().background == background) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.background = background;
        return Result<void>::Success();
    }

    return writer_.Write(TextureBackgroundTarget, NameOf(background));
}

Result<void> TextureEditorPreferences::SetDrawBorder(bool isDrawn) noexcept {
    if (Values().drawBorder == isDrawn) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.drawBorder = isDrawn;
        return Result<void>::Success();
    }

    return writer_.Write(TextureDrawBorderTarget,
                         isDrawn ? StringView("true") : StringView("false"));
}

Result<void> TextureEditorPreferences::Attach(config::ConfigContext& config,
                                              platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<TextureEditorSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const TextureEditorSettings*>(value.Value());
    return Result<void>::Success();
}

void TextureEditorPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

bool SameTextureEditorSettings(const TextureEditorSettings& left,
                               const TextureEditorSettings& right) noexcept {
    return left.fit == right.fit && left.sampling == right.sampling &&
           left.background == right.background && left.backgroundColor == right.backgroundColor &&
           left.checkerColorOne == right.checkerColorOne &&
           left.checkerColorTwo == right.checkerColorTwo && left.checkerSize == right.checkerSize &&
           left.drawBorder == right.drawBorder && left.borderColor == right.borderColor;
}

} // namespace rocks::editor
