#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorPreferences.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFont/FontEditorSettings.generated.h>

// Docs/Design/Font 17.3절.
namespace rocks::editor {

namespace {

namespace font_editor_preferences_file {

// 설정 필드의 사용자 층 경로다(FontEditorSettings의 Settings 지정자·도구 이름과 같다). 색은 성분
// 넷으로 쓴다.
struct ColorTargets {
    StringView channels[4];
};

constexpr ColorTargets BackgroundTargets{
    {"Editor.FontEditor.backgroundColor.r", "Editor.FontEditor.backgroundColor.g",
     "Editor.FontEditor.backgroundColor.b", "Editor.FontEditor.backgroundColor.a"}};
constexpr ColorTargets ForegroundTargets{
    {"Editor.FontEditor.foregroundColor.r", "Editor.FontEditor.foregroundColor.g",
     "Editor.FontEditor.foregroundColor.b", "Editor.FontEditor.foregroundColor.a"}};
// "255"까지 담는다.
constexpr usize ChannelTextBytes = 8;

} // namespace font_editor_preferences_file

} // namespace

using namespace font_editor_preferences_file;

LinearColor FontEditorPreferences::ColorOf(FontPreviewColor which) const noexcept {
    const FontEditorSettings& values = Values();
    return LinearColor::FromSRGB(which == FontPreviewColor::Background ? values.backgroundColor
                                                                       : values.foregroundColor);
}

Result<void> FontEditorPreferences::SetColor(FontPreviewColor which,
                                             const LinearColor& color) noexcept {
    const bool isBackground = which == FontPreviewColor::Background;
    const Color chosen = color.ToSRGB();
    if ((isBackground ? Values().backgroundColor : Values().foregroundColor) == chosen) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        (isBackground ? own_.backgroundColor : own_.foregroundColor) = chosen;
        return Result<void>::Success();
    }

    SystemAllocator allocator;
    StringBuilder<ChannelTextBytes> texts[4] = {
        StringBuilder<ChannelTextBytes>(allocator), StringBuilder<ChannelTextBytes>(allocator),
        StringBuilder<ChannelTextBytes>(allocator), StringBuilder<ChannelTextBytes>(allocator)};
    const uint8 channels[4] = {chosen.r, chosen.g, chosen.b, chosen.a};
    const ColorTargets& targets = isBackground ? BackgroundTargets : ForegroundTargets;
    UserSettingValue values[4];
    for (usize index = 0; index < 4; ++index) {
        if (auto written = texts[index].TryAppendFormat("{}", static_cast<uint32>(channels[index]));
            !written) {
            return written;
        }

        values[index] = {.target = targets.channels[index], .value = texts[index].View()};
    }

    return writer_.Write(values);
}

Result<void> FontEditorPreferences::Attach(config::ConfigContext& config,
                                           platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<FontEditorSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const FontEditorSettings*>(value.Value());
    return Result<void>::Success();
}

void FontEditorPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
