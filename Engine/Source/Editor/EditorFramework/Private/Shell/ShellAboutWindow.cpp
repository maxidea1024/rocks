#include "ShellAboutWindow.h"

#include "../Home/HomeStyle.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Base/Compiler.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Window/ModalWindow.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AboutTitleText = Loc("Shell.About.Title", "About Rocks Strata");
constexpr TextLiteral AboutProductText = Loc("Shell.About.Product", "Rocks Strata");
constexpr TextLiteral AboutVersionText = Loc("Shell.About.Version", "Version: {Version}");
constexpr TextLiteral AboutPlatformText =
    Loc("Shell.About.Platform", "Platform: {Platform} ({Architecture})");

// UE SAboutScreen 값이다: 창 폭 720, 둘레 16, 그림 688×317, 이름과 버전의 위아래 4, 이름 Bold 13.
constexpr float AboutWidth = 720.0f;
constexpr float AboutPadding = 16.0f;
constexpr Vec2 AboutPictureSize{688.0f, 317.0f};
constexpr float AboutLogoSize = 160.0f;
constexpr float AboutLineGap = 4.0f;
constexpr float AboutTitleFontSize = 13.0f;

constexpr StringView PlatformName() noexcept {
    return IsWindows ? "Windows" : IsMac ? "macOS" : "Linux";
}

constexpr StringView ArchitectureName() noexcept {
    return IsX64 ? "x86_64" : "arm64";
}

Result<SharedPtr<ui::Element>> MakePicture(Allocator& allocator) noexcept {
    auto picture = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto logo = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!picture || !logo) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    const Vec2 logoSize{AboutLogoSize, AboutLogoSize};
    const Vec2 margin = (AboutPictureSize - logoSize) * 0.5f;
    logo.Value()->SetDesiredSize(logoSize);
    auto built = logo.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::RocksLogo, logoSize, ui::ThemeSlot::White));
    if (built) {
        built = picture.Value()->Construct(ui::Frame::Args{
            .content = logo.Value(), .padding = Vec4{margin.x, margin.y, margin.x, margin.y}});
    }

    if (built) {
        built = picture.Value()->SetStyleBrush(ui::StyleBrush::Color(HomeBackgroundColor()));
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(picture.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

} // namespace

ShellAboutWindow::ShellAboutWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)) {
}

ShellAboutWindow::~ShellAboutWindow() {
    DetachWindow();
}

void ShellAboutWindow::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellAboutWindow::DetachWindow() noexcept {
    Close();
    anchor_.Reset();
}

Result<void> ShellAboutWindow::Open() noexcept {
    if (IsOpen()) {
        return Result<void>::Success();
    }

    if (!anchor_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto content = Build();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    ShellAboutWindow* self = this;
    auto opened = ui::OpenModalWindow(
        *anchor_,
        {.title = AboutTitleText,
         .onCloseRequested = Delegate<void()>::CreateLambda([self]() noexcept { self->Close(); }),
         .onRemoved = Delegate<void()>::CreateLambda([self]() noexcept { self->window_ = 0; })},
        content.Value());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    window_ = opened.Value();
    return Result<void>::Success();
}

void ShellAboutWindow::Close() noexcept {
    if (!IsOpen() || !anchor_) {
        return;
    }

    if (auto closed = ui::CloseModalWindow(*anchor_, window_); !closed) {
        Log::Warning(LogEditorFramework, "The About window could not be closed ({Error})",
                     ErrorCodeName(closed.Error()));
    }

    window_ = 0;
}

Result<SharedPtr<ui::Element>> ShellAboutWindow::BuildDetails() noexcept {
    auto details = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto title = ui::MakeStyledLabel(
        allocator_, shaper_, AboutProductText,
        ui::FontStyle{.typeface = ui::Typeface::Bold, .size = AboutTitleFontSize});
    if (!details || !title) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    const ui::ColorRef color{.source = ui::ColorSource::Theme,
                             .slot = ui::ThemeSlot::ForegroundHover};
    title.Value()->SetColor(color);
    auto built =
        details.Value()->TryAddSlot(title.Value(), {.before = AboutLineGap, .after = AboutLineGap});
    // 버전과 플랫폼 글도 같은 색이다(글 칸은 물려받은 전경색을 쓴다).
    if (built) {
        built = details.Value()->SetForegroundColor(color);
    }

    char version[EngineVersion::TextBytes];
    const usize length = build::CurrentEngineVersion().ToChars(version);
    const struct {
        Text text;
        float gap;
    } lines[] = {
        {AboutVersionText.Format({{"Version", Text::FromValue(StringView(version, length))}}),
         AboutLineGap},
        {AboutPlatformText.Format({{"Platform", Text::FromValue(PlatformName())},
                                   {"Architecture", Text::FromValue(ArchitectureName())}}),
         0.0f},
    };
    const TextContextProvider* provider = DefaultTextContextProvider();
    const TextContextSnapshot context =
        provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    for (const auto& line : lines) {
        if (!built) {
            break;
        }

        auto text = SharedPtr<ui::EditableText>::TryMake(allocator_, allocator_, shaper_, clipboard,
                                                         /*multiline*/ false);
        auto shown = ResolveText(line.text, context);
        if (!text || !shown) {
            built = Result<void>::Failure(!text ? text.Error() : shown.Error());
            break;
        }

        built = text.Value()->Initialize(shown.Value().value.View(), ui::FontStyle{});

        if (built) {
            text.Value()->SetReadOnly(true);
            built =
                details.Value()->TryAddSlot(text.Value(), {.before = line.gap, .after = line.gap});
        }
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(details.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> ShellAboutWindow::Build() noexcept {
    auto root = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto close = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto picture = MakePicture(allocator_);
    auto details = BuildDetails();
    if (!root || !box || !stack || !close || !picture || !details) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    ShellAboutWindow* self = this;
    auto built = close.Value()->Initialize(
        {.kind = ui::ActionButtonKind::Primary,
         .text = ui::CommonText::Close,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->Close(); })});
    if (built) {
        built = stack.Value()->TryAddSlot(picture.Value(), ui::Auto);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(details.Value(), {.before = AboutPadding});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(
            close.Value(), {.before = AboutPadding, .alignment = ui::StackAlignment::End});
    }

    if (built) {
        built = root.Value()->Construct(ui::Frame::Args{
            .content = stack.Value(),
            .padding = Vec4{AboutPadding, AboutPadding, AboutPadding, AboutPadding}});
    }

    if (built) {
        built = root.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (built) {
        built = box.Value()->SetWidthOverride(AboutWidth);
    }

    if (built) {
        built = box.Value()->TryAddChild(root.Value());
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(box.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

} // namespace rocks::editor
