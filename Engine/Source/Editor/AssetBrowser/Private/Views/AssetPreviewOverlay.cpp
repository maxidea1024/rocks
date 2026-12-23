#include "AssetPreviewOverlay.h"

#include "../Model/AssetBrowserModel.h"
#include "AssetBrowserRowHost.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 단추 그림 크기와 여백이다(UE "MediaAsset.AssetActions.Play.Large" 40, 상자 여백 2).
constexpr Vec2 PreviewIconSize{40, 40};
constexpr float PreviewButtonMargin = 2.0f;
constexpr TextLiteral PlayToolTipText = Loc("AssetBrowser.Preview.Play", "Play selected sound");
constexpr TextLiteral StopToolTipText = Loc("AssetBrowser.Preview.Stop", "Stop selected sound");

} // namespace

AssetPreviewOverlay::AssetPreviewOverlay(Allocator& allocator, AssetBrowserRowHost& host) noexcept
    : Element(allocator), allocator_(allocator), host_(host) {
    SetVisibility(ui::Visibility::Collapsed);
}

AssetPreviewOverlay::~AssetPreviewOverlay() noexcept = default;

Result<void> AssetPreviewOverlay::Initialize() noexcept {
    if (play_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto play = MakeButton(ui::icons::Play, PlayToolTipText, false);
    if (!play) {
        return Result<void>::Failure(play.Error());
    }

    auto stop = MakeButton(ui::icons::Stop, StopToolTipText, true);
    if (!stop) {
        return Result<void>::Failure(stop.Error());
    }

    auto added = TryAddChild(play.Value());
    if (added) {
        added = TryAddChild(stop.Value());
    }

    if (added) {
        play_ = Move(play.Value());
        stop_ = Move(stop.Value());
    }

    return added;
}

Result<SharedPtr<ui::Button>> AssetPreviewOverlay::MakeButton(ui::VectorImageKey icon,
                                                              const TextLiteral& toolTip,
                                                              bool playing) noexcept {
    using MadeButton = Result<SharedPtr<ui::Button>>;
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!frame || !button) {
        return MadeButton::Failure(ErrorCode::OutOfMemory);
    }

    AssetPreviewOverlay* self = this;
    frame.Value()->SetDesiredSize(PreviewIconSize);
    auto ready = frame.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, PreviewIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = button.Value()->Construct(
            {.content = frame.Value(),
             .style = ui::SimpleButtonStyle(),
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->Toggle(); }),
             .focusable = false});
    }

    if (ready) {
        ready = button.Value()->BindVisibility(
            Delegate<ui::Visibility()>::CreateLambda([self, playing]() noexcept {
                const bool shown = self->IsPlaying() ? playing : !playing && self->hoverCount_ != 0;
                return shown ? ui::Visibility::Visible : ui::Visibility::Hidden;
            }));
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, host_.Shaper(), Text(toolTip));
    }

    if (!ready) {
        return MadeButton::Failure(ready.Error());
    }

    // 타일이 끌기 커서를 쓰더라도 단추 위에서는 보통 커서다(UE와 같다).
    button.Value()->SetCursorOverride(input::MouseCursor::Arrow);
    return button;
}

void AssetPreviewOverlay::Bind(uint64 key) noexcept {
    const AssetBrowserModel& model = host_.Model();
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    const bool isAsset = entry.IsValid() && !entry.folder;
    type_ = isAsset ? model.Type(model.ItemAt(entry.index).type).id : TypeId{};
    // 미리듣기가 있는 종류일 때만 색인을 찾는다(타일을 굴릴 때마다 부른다).
    asset_ = isAsset && Preview() != nullptr ? host_.AssetIdOf(key) : AssetId{};
    SetVisibility(asset_.IsNull() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

ui::Button* AssetPreviewOverlay::PlayButton() const noexcept {
    return play_.Get();
}

ui::Button* AssetPreviewOverlay::StopButton() const noexcept {
    return stop_.Get();
}

const AssetPreview* AssetPreviewOverlay::Preview() const noexcept {
    const AssetKindRegistry* kinds = host_.Kinds();
    return kinds != nullptr && type_ != TypeId{} ? kinds->Preview(type_) : nullptr;
}

bool AssetPreviewOverlay::IsPlaying() const noexcept {
    if (asset_.IsNull()) {
        return false;
    }

    const AssetPreview* preview = Preview();
    return preview != nullptr && preview->isPlaying.Execute(asset_);
}

void AssetPreviewOverlay::Toggle() noexcept {
    if (asset_.IsNull()) {
        return;
    }

    if (const AssetPreview* preview = Preview()) {
        preview->toggle.Execute(asset_);
    }
}

void AssetPreviewOverlay::OnMouseEnter(uint32) noexcept {
    ++hoverCount_;
}

void AssetPreviewOverlay::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0) {
        --hoverCount_;
    }
}

Vec2 AssetPreviewOverlay::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AssetPreviewOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    ui::Button* const buttons[] = {play_.Get(), stop_.Get()};
    for (ui::Button* button : buttons) {
        if (button == nullptr) {
            continue;
        }

        const Vec2 wanted = button->GetDesiredSize();
        const Vec2 size{
            math::Min(wanted.x, math::Max(0.0f, geometry.size.x - 2 * PreviewButtonMargin)),
            math::Min(wanted.y, math::Max(0.0f, geometry.size.y - 2 * PreviewButtonMargin))};
        const Vec2 at{(geometry.size.x - size.x) * 0.5f, (geometry.size.y - size.y) * 0.5f};
        if (auto arranged =
                button->ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
