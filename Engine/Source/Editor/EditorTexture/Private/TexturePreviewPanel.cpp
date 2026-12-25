#include "TexturePreviewPanel.h"

#include "EditorTextureLog.h"
#include "TextureEditorPreferences.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Localization/Loc.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/ActivityIndicator.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기의 그림 화면이다(Docs/Design/TextureEditor.ko.md 3장 3·7.3절).
namespace rocks::editor {

namespace {

// 텍스처 상태·저장·설정을 보는 주기(초)다. 캐시가 통지하지 않으므로 사람이 기다림을 느끼지 않을
// 만큼 짧게 본다.
constexpr double TexturePreviewPollSeconds = 0.1;
// 정보 글 바탕이다 — 밝은 그림과 바둑판 위에서도 글이 읽힌다.
constexpr LinearColor CaptionBackground{0.0f, 0.0f, 0.0f, 0.6f};
constexpr LinearColor PanelImageTint{1.0f, 1.0f, 1.0f, 1.0f};
constexpr float BorderPixels = 1.0f;
constexpr float HalfOf = 0.5f;
constexpr double PercentPerUnit = 100.0;

constexpr TextLiteral CompilingText =
    Loc("TextureEditor.Preview.Compiling", "Compiling texture...");
constexpr TextLiteral FailedText =
    Loc("TextureEditor.Preview.Failed", "The texture could not be compiled ({Reason})");
constexpr TextLiteral UnavailableText =
    Loc("AssetEditor.Preview.Unavailable", "The preview is not available");
constexpr TextLiteral UnsavedText =
    Loc("TextureEditor.Preview.Unsaved", "Save to update the preview");
constexpr TextLiteral CpuOnlyText =
    Loc("TextureEditor.Preview.CpuOnly", "This texture stays in CPU memory and has no preview");
constexpr TextLiteral DrawFailedText =
    Loc("TextureEditor.Preview.DrawFailed", "The preview could not be drawn ({Reason})");
constexpr TextLiteral InfoText =
    Loc("TextureEditor.Preview.Info", "{Width} × {Height} · {Format} · Mip {Mip} · {Zoom}%");
constexpr TextLiteral InfoSkippedText =
    Loc("TextureEditor.Preview.InfoSkipped",
        "{Width} × {Height} · {Format} · Mip {Mip} · {Zoom}% · Skipped mips: {Skipped}");

// 자식 자리의 평행 이동이다.
constexpr ui::AffineTransform2D PanelOffset(float x, float y) noexcept {
    return {1, 0, 0, 1, x, y};
}

// 배치 변환의 배율이다(물리 픽셀 ÷ 논리 단위 — UI 배치 변환은 균등 배율이다).
float LayoutScaleOf(const ui::Geometry& geometry) noexcept {
    const ui::AffineTransform2D& layout = geometry.layout;
    return math::Sqrt(layout.m00 * layout.m00 + layout.m10 * layout.m10);
}

// 경계선을 그리면 맞춤이 그 자리를 남긴다(UE CalculateTextureDimensions).
int32 FitMarginOf(const TextureEditorSettings& settings) noexcept {
    return settings.drawBorder ? static_cast<int32>(BorderPixels) : 0;
}

int32 PixelsOf(float logical, float scale) noexcept {
    return math::Max(math::RoundToInt32(logical * scale), 0);
}

} // namespace

TexturePreviewPanel::TexturePreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                         const TexturePreviewPanelArgs& args) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), args_(args) {
    state_.channels = args_.channels;
}

TexturePreviewPanel::~TexturePreviewPanel() noexcept {
    Release();
}

Result<void> TexturePreviewPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args_.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto status = ui::MakePlainLabel(allocator_, shaper_, Text(CompilingText), ui::NormalFontSize);
    if (!status) {
        return Result<void>::Failure(status.Error());
    }

    auto activity = SharedPtr<ui::ActivityIndicator>::TryMake(allocator_, allocator_, true);
    if (!activity) {
        return Result<void>::Failure(activity.Error());
    }

    statusLabel_ = Move(status.Value());
    activity_ = Move(activity.Value());
    statusLabel_->SetVisibility(ui::Visibility::Collapsed);
    activity_->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = BuildCaption(infoCaption_);
    if (built) {
        built = BuildCaption(noticeCaption_);
    }

    if (built) {
        built = TryAddChild(activity_);
    }

    if (built) {
        built = TryAddChild(statusLabel_);
    }

    if (!built) {
        return built;
    }

    SetClipping(ui::ElementClipping::ClipToBounds);
    settings_ = args_.preferences->Values();
    layout_.SetFitMargin(FitMarginOf(settings_));
    layout_.SetFit(settings_.fit);
    if (settings_.fit == TextureViewFit::Custom) {
        // 지난번 배율은 그 텍스처의 것이다 — 100%로 연다.
        layout_.SetZoomStep(0);
    }

    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> TexturePreviewPanel::BuildCaption(Caption& out) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(CompilingText), ui::SmallFontSize);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!label || !frame) {
        return Result<void>::Failure(!label ? label.Error() : frame.Error());
    }

    const ui::StyleMetrics& metrics = ui::DefaultStyleMetrics();
    if (auto built = frame.Value()->Construct(
            {.content = SharedPtr<ui::Element>(label.Value()),
             .brush = ui::Brush::RoundedBox(CaptionBackground, metrics.radius.control),
             .padding = Vec4(metrics.spacing.medium, metrics.spacing.xSmall, metrics.spacing.medium,
                             metrics.spacing.xSmall)});
        !built) {
        return built;
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    out.label = Move(label.Value());
    out.frame = Move(frame.Value());
    out.frame->SetVisibility(ui::Visibility::Collapsed);
    return TryAddChild(out.frame);
}

void TexturePreviewPanel::ShowCaption(Caption& caption, const Text& text) noexcept {
    if (!caption.frame) {
        return;
    }

    if (text.IsEmpty()) {
        caption.frame->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    if (auto bound = ui::BindPlainLabel(*caption.label, shaper_, text, ui::SmallFontSize); !bound) {
        Log::Warning(LogEditorTexture, "A texture preview caption could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
        return;
    }

    // 글은 누름을 받지 않는다(끌기·휠은 화면이 받는다).
    caption.frame->SetVisibility(ui::Visibility::HitTestInvisible);
    InvalidateLayout();
}

void TexturePreviewPanel::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    timer_.Reset();
    onInfoChanged_ = {};
    onToolsChanged_ = {};
    commands_.Reset();
    if (args_.scenes != nullptr && !target_.IsNull()) {
        if (args_.textures != nullptr) {
            args_.textures->Cancel(target_);
        }

        args_.scenes->ReleaseRenderTarget(target_);
    }

    target_ = {};
    hasImage_ = false;
    ReleaseTexture();
    args_.scenes = nullptr;
    args_.textures = nullptr;
    args_.packages = nullptr;
    InvalidatePaint();
}

void TexturePreviewPanel::SetOnInfoChanged(InfoChangedHandler&& handler) noexcept {
    onInfoChanged_ = Move(handler);
}

void TexturePreviewPanel::SetOnToolsChanged(InfoChangedHandler&& handler) noexcept {
    onToolsChanged_ = Move(handler);
}

void TexturePreviewPanel::SetCommands(SharedPtr<ui::CommandList> commands) noexcept {
    commands_ = Move(commands);
}

bool TexturePreviewPanel::UsesChannels() const noexcept {
    return !ready_ || TextureViewUsesChannels(info_);
}

uint32 TexturePreviewPanel::ShownMip() const noexcept {
    return ready_ ? TextureViewShownMip(info_, state_, layout_) : 0;
}

void TexturePreviewPanel::PressChannel(render::TextureInspectorChannel channel,
                                       bool solo) noexcept {
    state_.channels = solo ? SoloTextureChannel(state_.channels, channel, args_.channels)
                           : ToggleTextureChannel(state_.channels, channel);
    ViewChanged();
}

void TexturePreviewPanel::SetMipFixed(bool isFixed) noexcept {
    if (state_.fixedMip == isFixed) {
        return;
    }

    if (isFixed) {
        // 보던 mip에서 시작한다 — 켜는 순간 그림이 바뀌지 않는다.
        state_.mip = ShownMip();
    }

    state_.fixedMip = isFixed;
    ViewChanged();
    onToolsChanged_.ExecuteIfBound();
}

void TexturePreviewPanel::SetMip(uint32 mip) noexcept {
    state_.fixedMip = true;
    state_.mip = mip;
    state_.mip = ShownMip();
    ViewChanged();
}

void TexturePreviewPanel::StepMip(int32 delta) noexcept {
    if (!ready_) {
        return;
    }

    // 0 아래로는 가지 않는다(위쪽은 SetMip이 자른다).
    const int64 next = static_cast<int64>(ShownMip()) + delta;
    SetMip(static_cast<uint32>(math::Max(next, int64{0})));
    onToolsChanged_.ExecuteIfBound();
}

void TexturePreviewPanel::SetExposure(float stops) noexcept {
    if (!math::IsFinite(stops)) {
        return;
    }

    state_.exposure = math::Clamp(stops, TextureViewMinExposure, TextureViewMaxExposure);
    ViewChanged();
}

void TexturePreviewPanel::SetSlice(uint32 slice) noexcept {
    state_.slice = slice;
    ViewChanged();
}

void TexturePreviewPanel::SetFace(uint32 face) noexcept {
    if (state_.face == face || face > graphics::CubeFaceCount) {
        return;
    }

    state_.face = face;
    UpdateContentSize();
    ViewChanged();
    onToolsChanged_.ExecuteIfBound();
}

void TexturePreviewPanel::SetDesaturated(bool isDesaturated) noexcept {
    state_.desaturate = isDesaturated;
    ViewChanged();
}

void TexturePreviewPanel::SetFit(TextureViewFit fit) noexcept {
    layout_.SetFit(fit);
    ViewChanged();
}

void TexturePreviewPanel::SetZoomStep(int32 step) noexcept {
    layout_.SetZoomStep(step);
    ViewChanged();
}

void TexturePreviewPanel::ZoomBy(int32 steps) noexcept {
    layout_.ZoomBy(steps, Vec2d{static_cast<double>(pixelSize_.x) * HalfOf,
                                static_cast<double>(pixelSize_.y) * HalfOf});
    ViewChanged();
}

void TexturePreviewPanel::Refresh() noexcept {
    if (!initialized_ || released_) {
        return;
    }

    TakeFirstFocus();
    UpdateSave();
    // 만들지 못한 타깃을 다시 만든다(배치는 크기가 바뀔 때만 만든다).
    EnsureTarget();
    UpdateTexture();
    const TextureEditorSettings& settings = args_.preferences->Values();
    if (!SameTextureEditorSettings(settings_, settings)) {
        // 맞춤 방식은 여는 때만 쓴다 — 다른 창에서 바꾼 맞춤이 이 창의 자리를 옮기지 않는다.
        settings_ = settings;
        layout_.SetFitMargin(FitMarginOf(settings_));
        ViewChanged();
    }

    if (drawPending_) {
        DrawTexture();
    }
}

void TexturePreviewPanel::UpdateSave() noexcept {
    // 저장한 판은 셸이 AssetManager에 알리고 텍스처 캐시가 새 handle로 바꾼다(Strata 49장) —
    // 여기서는 저장하지 않은 변경만 알린다.
    const EditorPackageInfo* package =
        args_.packages != nullptr ? args_.packages->Find(args_.texture) : nullptr;
    SetNotice(package != nullptr && package->dirty ? TexturePreviewNotice::Unsaved
                                                   : TexturePreviewNotice::None);
}

Result<void> TexturePreviewPanel::AcquireTexture() noexcept {
    if (acquired_) {
        return Result<void>::Success();
    }

    auto acquired = args_.textures->Acquire(args_.texture);
    acquired_ = acquired.IsOk();
    return acquired;
}

void TexturePreviewPanel::ReleaseTexture() noexcept {
    if (acquired_ && args_.textures != nullptr) {
        args_.textures->Release(args_.texture);
    }

    acquired_ = false;
}

void TexturePreviewPanel::UpdateTexture() noexcept {
    if (args_.textures == nullptr || args_.scenes == nullptr || !args_.textures->IsReady()) {
        if (SetStatus(TexturePreviewStatus::Unavailable)) {
            onInfoChanged_.ExecuteIfBound();
        }

        return;
    }

    TextureRenderInfo now;
    auto found = AcquireTexture();
    if (found && !args_.textures->Find(args_.texture, now)) {
        found = Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!found) {
        now.state = TextureRenderState::Failed;
        now.error = found.Error();
    }

    bool changed = false;
    drawable_ = now.state == TextureRenderState::Ready;
    switch (now.state) {
    case TextureRenderState::Loading:
    case TextureRenderState::Uploading:
        changed = SetStatus(TexturePreviewStatus::Compiling);
        break;
    case TextureRenderState::Failed:
        changed = SetStatus(TexturePreviewStatus::Failed, now.error);
        break;
    case TextureRenderState::CpuPlaceholder:
        changed = SetStatus(TexturePreviewStatus::CpuOnly);
        break;
    case TextureRenderState::Ready: {
        const bool isNew = !ready_ || !(now.handle == info_.handle) || now.baseMip != info_.baseMip;
        if (isNew) {
            info_ = now;
            ready_ = true;
            UpdateContentSize();
            drawError_ = ErrorCode::None;
        }

        // 저장한 새 판을 준비하는 동안은 옛 그림 위에 알린다(보기를 바꾸면 옛 판으로 그린다).
        if (now.refreshing) {
            changed = SetStatus(TexturePreviewStatus::Compiling);
        } else if (drawError_ != ErrorCode::None) {
            changed = SetStatus(TexturePreviewStatus::DrawFailed, drawError_);
        } else if (reportedTargetError_ != ErrorCode::None) {
            changed = SetStatus(TexturePreviewStatus::DrawFailed, reportedTargetError_);
        } else {
            changed = SetStatus(TexturePreviewStatus::None);
        }

        if (isNew) {
            ViewChanged();
            changed = true;
        }

        break;
    }
    }

    // 텍스처와 상태가 함께 바뀌어도 한 번만 알린다(세부를 고치던 입력이 두 번 끊기지 않는다).
    if (changed) {
        onInfoChanged_.ExecuteIfBound();
    }
}

bool TexturePreviewPanel::SetStatus(TexturePreviewStatus status, ErrorCode error) noexcept {
    if (status_ == status && statusError_ == error) {
        return false;
    }

    status_ = status;
    statusError_ = error;
    if (status == TexturePreviewStatus::Failed) {
        Log::Error(LogEditorTexture, "The texture preview could not load its texture ({Error})",
                   ErrorCodeName(error));
    }

    UpdateMessages();
    return true;
}

void TexturePreviewPanel::SetNotice(TexturePreviewNotice notice) noexcept {
    if (notice_ == notice) {
        return;
    }

    notice_ = notice;
    UpdateMessages();
}

void TexturePreviewPanel::UpdateMessages() noexcept {
    const auto withReason = [this](TextLiteral text) noexcept {
        return Text::Format(Text(text), {{"Reason", Text::FromValue(ErrorCodeName(statusError_))}});
    };
    Text status;
    switch (status_) {
    case TexturePreviewStatus::None:
        break;
    case TexturePreviewStatus::Compiling:
        status = Text(CompilingText);
        break;
    case TexturePreviewStatus::Failed:
        status = withReason(FailedText);
        break;
    case TexturePreviewStatus::CpuOnly:
        status = Text(CpuOnlyText);
        break;
    case TexturePreviewStatus::DrawFailed:
        status = withReason(DrawFailedText);
        break;
    case TexturePreviewStatus::Unavailable:
        status = Text(UnavailableText);
        break;
    }

    // 앞 그림이 남아 있으면 그림을 가리지 않게 아래 알림 자리에 보인다.
    const bool isOverImage = hasImage_ && !status.IsEmpty();
    const bool isCentered = !hasImage_ && !status.IsEmpty();
    if (isCentered) {
        if (auto bound = ui::BindPlainLabel(*statusLabel_, shaper_, status, ui::NormalFontSize);
            !bound) {
            Log::Warning(LogEditorTexture,
                         "The texture preview status could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    statusLabel_->SetVisibility(isCentered ? ui::Visibility::HitTestInvisible
                                           : ui::Visibility::Collapsed);
    activity_->SetVisibility(isCentered && status_ == TexturePreviewStatus::Compiling
                                 ? ui::Visibility::HitTestInvisible
                                 : ui::Visibility::Collapsed);
    if (isOverImage) {
        ShowCaption(noticeCaption_, status);
    } else if (notice_ == TexturePreviewNotice::Unsaved) {
        ShowCaption(noticeCaption_, Text(UnsavedText));
    } else {
        ShowCaption(noticeCaption_, Text());
    }

    InvalidateLayout();
}

void TexturePreviewPanel::StartTimer() noexcept {
    if (timer_ || released_) {
        return;
    }

    // 트리 밖이면 타이머 주인이 될 수 없다(붙은 뒤 배치가 다시 부른다).
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (app == nullptr || !self) {
        return;
    }

    TexturePreviewPanel* panel = this;
    auto timer =
        app->StartTimer(self, TexturePreviewPollSeconds,
                        Delegate<void()>::CreateLambda([panel]() noexcept { panel->Refresh(); }));
    if (!timer) {
        if (reportedTimerError_ != timer.Error()) {
            reportedTimerError_ = timer.Error();
            Log::Error(LogEditorTexture, "The texture preview timer could not start ({Error})",
                       ErrorCodeName(timer.Error()));
        }

        return;
    }

    timer_ = Move(timer.Value());
}

void TexturePreviewPanel::TakeFirstFocus() noexcept {
    ui::Application* app = focusTaken_ ? nullptr : ui::Application::Find(*this);
    if (app == nullptr) {
        return;
    }

    focusTaken_ = true;
    if (const uint32 user = app->LastInputUser(); !app->GetFocus(user)) {
        // 거부되면(창이 막힌 동안) 사용자가 누를 때 받는다.
        (void)app->SetFocus(user, *this);
    }
}

Vec2 TexturePreviewPanel::ComputeDesiredSize(float) const noexcept {
    // 독 칸이 크기를 정한다.
    return Vec2();
}

Result<void> TexturePreviewPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_ || released_) {
        return Result<void>::Success();
    }

    const IntVec2 before = pixelSize_;
    const float scaleBefore = dpiScale_;
    dpiScale_ = LayoutScaleOf(geometry);
    pixelSize_ =
        IntVec2{PixelsOf(geometry.size.x, dpiScale_), PixelsOf(geometry.size.y, dpiScale_)};
    if (!(pixelSize_ == before) || dpiScale_ != scaleBefore) {
        layout_.SetViewportSize(pixelSize_);
        EnsureTarget();
        ViewChanged();
    }

    StartTimer();

    const float inset = ui::DefaultStyleMetrics().spacing.medium;
    const Vec2 center = geometry.size * HalfOf;
    const auto place = [&](ui::Element& child, Vec2 position) noexcept -> Result<void> {
        return child.ArrangeIfNeeded(geometry.MakeChild(
            child.GetDesiredSize(), PanelOffset(position.x, position.y), {}, {}));
    };

    Result<void> arranged = Result<void>::Success();
    const bool isBusy = activity_->GetVisibility() != ui::Visibility::Collapsed;
    const Vec2 busy = isBusy ? activity_->GetDesiredSize() : Vec2();
    if (statusLabel_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = statusLabel_->GetDesiredSize();
        const float gap = isBusy ? inset : 0.0f;
        const float top = center.y - (busy.y + gap + size.y) * HalfOf;
        if (isBusy) {
            arranged = place(*activity_, Vec2{center.x - busy.x * HalfOf, top});
        }

        if (arranged) {
            arranged = place(*statusLabel_, Vec2{center.x - size.x * HalfOf, top + busy.y + gap});
        }
    }

    const bool hasInfo = infoCaption_.frame->GetVisibility() != ui::Visibility::Collapsed;
    const Vec2 infoSize = hasInfo ? infoCaption_.frame->GetDesiredSize() : Vec2();
    if (arranged && hasInfo) {
        arranged = place(*infoCaption_.frame, Vec2{inset, geometry.size.y - inset - infoSize.y});
    }

    if (arranged && noticeCaption_.frame->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = noticeCaption_.frame->GetDesiredSize();
        // 좁아서 한 줄에 둘이 서지 못하면 정보 글 위에 놓는다.
        const bool fits = inset + infoSize.x + inset + size.x + inset <= geometry.size.x;
        const float bottom = geometry.size.y - inset - (fits ? 0.0f : infoSize.y + inset);
        arranged = place(*noticeCaption_.frame,
                         Vec2{fits ? geometry.size.x - inset - size.x : inset, bottom - size.y});
    }

    return arranged;
}

void TexturePreviewPanel::EnsureTarget() noexcept {
    // 접힌 칸(크기 0)은 타깃을 그대로 둔다.
    if (args_.scenes == nullptr || pixelSize_.x <= 0 || pixelSize_.y <= 0 ||
        (!target_.IsNull() && targetSize_ == pixelSize_)) {
        return;
    }

    const uint32 width = static_cast<uint32>(pixelSize_.x);
    const uint32 height = static_cast<uint32>(pixelSize_.y);
    Result<void> made = Result<void>::Success();
    if (target_.IsNull()) {
        auto created = args_.scenes->CreateRenderTarget(width, height);
        if (created) {
            target_ = created.Value();
        } else {
            made = Result<void>::Failure(created.Error());
        }
    } else {
        made = args_.scenes->ResizeRenderTarget(target_, width, height);
    }

    // 새 크기의 타깃에는 아직 그림이 없다.
    if (hasImage_) {
        hasImage_ = false;
        UpdateMessages();
    }

    if (!made) {
        if (reportedTargetError_ != made.Error()) {
            reportedTargetError_ = made.Error();
            Log::Error(LogEditorTexture,
                       "The texture preview render target could not be made ({Error})",
                       ErrorCodeName(made.Error()));
        }

        return;
    }

    targetSize_ = pixelSize_;
    reportedTargetError_ = ErrorCode::None;
}

void TexturePreviewPanel::UpdateContentSize() noexcept {
    layout_.SetContentSize(ready_ ? TextureViewContentSize(info_, state_) : IntVec2{});
}

void TexturePreviewPanel::ViewChanged() noexcept {
    drawPending_ = true;
    drawError_ = ErrorCode::None;
    DrawTexture();
    UpdateInfoText();
    InvalidatePaint();
}

void TexturePreviewPanel::DrawTexture() noexcept {
    // 캐시에 그릴 판이 없으면(로드·실패·CPU 전용) 앞 그림을 둔다.
    if (args_.textures == nullptr || !ready_ || !drawable_ || target_.IsNull() ||
        !(targetSize_ == pixelSize_) || !layout_.IsVisible()) {
        return;
    }

    const TexturePreviewView view =
        MakeTextureEditorView(args_.texture, info_, state_, settings_, layout_, dpiScale_);
    if (auto drawn = args_.textures->Draw(target_, view); !drawn) {
        if (reportedDrawError_ != drawn.Error()) {
            reportedDrawError_ = drawn.Error();
            Log::Error(LogEditorTexture, "The texture preview could not be drawn ({Error})",
                       ErrorCodeName(drawn.Error()));
        }

        // 준비를 기다리는 것과 메모리 부족은 다음 주기에 다시 한다. 나머지는 다시 걸어도 같다.
        if (drawn.Error() != ErrorCode::NotReady && drawn.Error() != ErrorCode::OutOfMemory) {
            drawPending_ = false;
            drawError_ = drawn.Error();
            if (SetStatus(TexturePreviewStatus::DrawFailed, drawError_)) {
                onInfoChanged_.ExecuteIfBound();
            }
        }

        return;
    }

    reportedDrawError_ = ErrorCode::None;
    drawPending_ = false;
    hasImage_ = true;
    UpdateMessages();
    InvalidatePaint();
}

void TexturePreviewPanel::UpdateInfoText() noexcept {
    if (!ready_) {
        ShowCaption(infoCaption_, Text());
        return;
    }

    Text width = Text::Integer(info_.width);
    Text height = Text::Integer(info_.height);
    Text format = Text::FromValue(StringView(graphics::PixelFormatName(info_.format)));
    Text mip = Text::Integer(ShownMip());
    Text zoom = Text::Integer(math::Max(math::RoundToInt32(layout_.Zoom() * PercentPerUnit), 1));
    if (info_.baseMip == 0) {
        ShowCaption(infoCaption_, Text::Format(Text(InfoText), {{"Width", Move(width)},
                                                                {"Height", Move(height)},
                                                                {"Format", Move(format)},
                                                                {"Mip", Move(mip)},
                                                                {"Zoom", Move(zoom)}}));
        return;
    }

    // 쿠킹했지만 GPU에 올리지 않은 위쪽 mip이 있다.
    ShowCaption(infoCaption_,
                Text::Format(Text(InfoSkippedText), {{"Width", Move(width)},
                                                     {"Height", Move(height)},
                                                     {"Format", Move(format)},
                                                     {"Mip", Move(mip)},
                                                     {"Zoom", Move(zoom)},
                                                     {"Skipped", Text::Integer(info_.baseMip)}}));
}

Result<void> TexturePreviewPanel::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // 그림이 오기 전과 크기를 바꾸는 동안의 바탕이다.
    const ui::PaintBox background{GetGeometry(), LinearColor::FromSRGB(settings_.backgroundColor),
                                  layer};
    if (auto painted = list.TryAddBox(background); !painted) {
        return painted;
    }

    if (!hasImage_ || target_.IsNull() || !(targetSize_ == pixelSize_)) {
        return Result<void>::Success();
    }

    ui::PaintBox image{GetGeometry(), PanelImageTint, layer};
    image.resource = target_;
    if (auto painted = list.TryAddBox(image); !painted) {
        return painted;
    }

    return settings_.drawBorder ? PaintBorder(list, layer) : Result<void>::Success();
}

Result<void> TexturePreviewPanel::PaintBorder(ui::PaintList& list, int32 layer) const noexcept {
    if (dpiScale_ <= 0.0f || !layout_.IsVisible()) {
        return Result<void>::Success();
    }

    // 그림 바로 바깥 한 픽셀이다 — 가장자리 texel을 가리지 않는다. viewport 밖 부분은 자른다.
    const Vec2d origin = layout_.Origin();
    const Vec2d drawn = layout_.DrawnSize();
    const float left = static_cast<float>(math::Round(origin.x)) - BorderPixels;
    const float top = static_cast<float>(math::Round(origin.y)) - BorderPixels;
    const float right = static_cast<float>(math::Round(origin.x + drawn.x));
    const float bottom = static_cast<float>(math::Round(origin.y + drawn.y));
    const Vec2 limit{static_cast<float>(pixelSize_.x), static_cast<float>(pixelSize_.y)};
    const float toLocal = 1.0f / dpiScale_;
    const LinearColor color = LinearColor::FromSRGB(settings_.borderColor);
    const auto paint = [&](float x0, float y0, float x1, float y1) noexcept -> Result<void> {
        const Vec2 minimum{math::Max(x0, 0.0f), math::Max(y0, 0.0f)};
        const Vec2 maximum{math::Min(x1, limit.x), math::Min(y1, limit.y)};
        if (maximum.x <= minimum.x || maximum.y <= minimum.y) {
            return Result<void>::Success();
        }

        const ui::PaintBox box{
            GetGeometry().MakeChild((maximum - minimum) * toLocal,
                                    PanelOffset(minimum.x * toLocal, minimum.y * toLocal), {}, {}),
            color, layer};
        return list.TryAddBox(box);
    };

    Result<void> painted = paint(left, top, right + BorderPixels, top + BorderPixels);
    if (painted) {
        painted = paint(left, bottom, right + BorderPixels, bottom + BorderPixels);
    }

    if (painted) {
        painted = paint(left, top + BorderPixels, left + BorderPixels, bottom);
    }

    if (painted) {
        painted = paint(right, top + BorderPixels, right + BorderPixels, bottom);
    }

    return painted;
}

bool TexturePreviewPanel::PixelOf(Vec2 position, Vec2d& pixel) const noexcept {
    const Result<Box2<float>> bounds = GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    // 창 좌표는 물리 픽셀이다.
    const Vec2 local = position - bounds.Value().min;
    pixel = Vec2d{static_cast<double>(local.x), static_cast<double>(local.y)};
    return true;
}

ui::PointerReply TexturePreviewPanel::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::PointerReply reply;
    Vec2d pixel;
    if (event.source != ui::PointerSource::Mouse || released_ || !PixelOf(event.position, pixel)) {
        return reply;
    }

    switch (event.type) {
    case ui::PointerEventType::Down:
        if (ui::Application* app = ui::Application::Find(*this)) {
            (void)app->SetFocus(event.userId, *this);
        }

        reply.handled = true;
        if (!dragging_ && (event.button == input::MouseButton::Right ||
                           event.button == input::MouseButton::Middle)) {
            dragging_ = true;
            dragButton_ = event.button;
            dragPixel_ = pixel;
        }

        reply.capture = dragging_;
        break;
    case ui::PointerEventType::Move:
        if (!dragging_) {
            break;
        }

        reply.handled = true;
        if (layout_.Pan(Vec2d{pixel.x - dragPixel_.x, pixel.y - dragPixel_.y})) {
            ViewChanged();
        }

        dragPixel_ = pixel;
        break;
    case ui::PointerEventType::Up:
        if (!dragging_) {
            break;
        }

        reply.handled = true;
        if (event.button == dragButton_) {
            dragging_ = false;
            reply.releaseCapture = true;
        } else {
            reply.capture = true;
        }

        break;
    case ui::PointerEventType::Wheel: {
        reply.handled = true;
        wheelRemainder_ += event.wheel;
        const int32 steps = static_cast<int32>(wheelRemainder_);
        if (steps != 0) {
            wheelRemainder_ -= static_cast<float>(steps);
            layout_.ZoomBy(steps, pixel);
            ViewChanged();
        }

        break;
    }
    case ui::PointerEventType::Cancel:
        dragging_ = false;
        break;
    }

    return reply;
}

ui::KeyReply TexturePreviewPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && commands_ &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

void TexturePreviewPanel::OnPointerCaptureLost(ui::PointerSource, uint32, uint32) noexcept {
    dragging_ = false;
}

} // namespace rocks::editor
