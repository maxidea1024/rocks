#include "AssetBrowserScrollPanel.h"

#include "AssetBrowserView.h"

#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 안내 글의 위 여백과 둘레 여백이다(UE SAssetView Construct).
constexpr float MessageTop = 14.0f;
constexpr float MessagePadding = 8.0f;

} // namespace

AssetBrowserScrollPanel::AssetBrowserScrollPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

Result<void> AssetBrowserScrollPanel::Initialize(const SharedPtr<ui::Element>& content,
                                                 ui::ListView& list) noexcept {
    if (!content || content_ || content->Parent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 목록을 감싼 가로 스크롤 뷰면 목록 안쪽 막대가 가로로 밀려나므로 바깥 막대를 단다(UE
    // ExternalScrollbar — 38.3절). 목록 그대로면 목록 막대다.
    SharedPtr<ui::ScrollBar> bar;
    if (content.Get() != &list) {
        auto made = SharedPtr<ui::ScrollBar>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        bar = made.Value();
    }

    auto added = TryAddChild(content);
    if (added && bar) {
        added = TryAddChild(bar);
    }

    if (!added) {
        return added;
    }

    content_ = content;
    bar_ = bar;
    list_ = &list;
    if (bar_) {
        list.SetExternalScrollBar(bar_);
    }

    return Result<void>::Success();
}

ui::ScrollBar* AssetBrowserScrollPanel::Bar() const noexcept {
    return list_ ? list_->GetScrollBar() : nullptr;
}

Result<void> AssetBrowserScrollPanel::ShowMessage(const SharedPtr<ui::TextShaper>& shaper,
                                                  const Text& text) noexcept {
    if (text.IsEmpty()) {
        if (message_) {
            message_->SetVisibility(ui::Visibility::Collapsed);
        }

        return Result<void>::Success();
    }

    if (!message_) {
        auto made = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto ready = made.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
        if (ready) {
            ready = TryAddChild(made.Value());
        }

        if (!ready) {
            return ready;
        }

        message_ = made.Value();
    }

    message_->SetVisibility(ui::Visibility::HitTestInvisible);
    return ui::BindPlainLabel(*message_, shaper, text, ui::NormalFontSize);
}

void AssetBrowserScrollPanel::SetDropView(AssetBrowserView& view) noexcept {
    dropView_ = &view;
}

void AssetBrowserScrollPanel::ResetDropHint() noexcept {
    hint_.Reset(*this);
}

Vec2 AssetBrowserScrollPanel::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> AssetBrowserScrollPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_ || !list_) {
        return Result<void>::Success();
    }

    // 바깥 막대 칸은 늘 둔다(목록 막대 Reserve와 달리 가로 스크롤 뷰 밖 칸이다).
    const float width = bar_ ? math::Min(geometry.size.x, bar_->GetDesiredSize().x) : 0.0f;
    const Vec2 contentSize{math::Max(0.0f, geometry.size.x - width), geometry.size.y};
    auto arranged =
        content_->ArrangeIfNeeded(geometry.MakeChild(contentSize, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged && message_ && message_->GetVisibility() != ui::Visibility::Collapsed) {
        const float messageWidth = math::Max(0.0f, contentSize.x - 2 * MessagePadding);
        const float height = message_->GetDesiredSize().y;
        const float top = (contentSize.y + MessageTop - height) * 0.5f;
        arranged = message_->ArrangeIfNeeded(
            geometry.MakeChild({messageWidth, height}, {1, 0, 0, 1, MessagePadding, top}, {}, {}));
    }

    if (!arranged || !bar_) {
        return arranged;
    }

    // 손잡이는 목록이 배치 때 맞춘다. 보임은 목록 넘침을 따른다.
    bar_->SetVisibility(list_->IsScrollbarVisible() ? ui::Visibility::Visible
                                                    : ui::Visibility::Hidden);
    ui::AffineTransform2D inverse;
    if (!geometry.render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ui::Geometry& listGeometry = list_->GetGeometry();
    const float top = inverse.Apply(listGeometry.render.Apply({0, 0})).y;
    return bar_->ArrangeIfNeeded(
        geometry.MakeChild({width, listGeometry.size.y}, {1, 0, 0, 1, contentSize.x, top}, {}, {}));
}

ui::DragOverReply AssetBrowserScrollPanel::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this,
                     dropView_ ? dropView_->DragOverArea(event) : ui::DragOverReply::Unhandled);
}

void AssetBrowserScrollPanel::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    if (dropView_) {
        dropView_->LeaveArea(event);
    }
}

bool AssetBrowserScrollPanel::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return dropView_ && dropView_->DropOnArea(event);
}

Result<void> AssetBrowserScrollPanel::OnPaintOverlay(ui::PaintList& list,
                                                     int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void AssetBrowserScrollPanel::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

} // namespace rocks::editor
