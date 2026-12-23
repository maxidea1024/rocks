#include "AssetBrowserAssetRow.h"
#include "AssetBrowserView.h"
#include "AssetBrowserViewMetrics.h"

#include "../AssetBrowserLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Asset Browser 본체의 타일 크기다(Docs/Design/RocksStrata 52.4절 11): 여섯 단계, Settings 메뉴의
// Thumbnail Size, Ctrl+휠, 사용자 설정.
namespace rocks::editor {

namespace {

constexpr TextLiteral ThumbnailsSectionText = Loc("AssetBrowser.Settings.Thumbnails", "Thumbnails");
constexpr TextLiteral ThumbnailSizeText =
    Loc("AssetBrowser.Settings.ThumbnailSize", "Thumbnail Size");
constexpr TextLiteral ThumbnailSizeToolTipText =
    Loc("AssetBrowser.Settings.ThumbnailSizeToolTip",
        "Adjust the size of thumbnails. You can also hold Ctrl and turn the mouse wheel over the "
        "tiles.");

// 메뉴의 한 단계다(UE SAssetView::ThumbnailSizeToDisplayName).
struct ThumbnailSizeChoice {
    AssetThumbnailSize size;
    TextLiteral label;
};

constexpr ThumbnailSizeChoice ThumbnailSizeChoices[] = {
    {AssetThumbnailSize::Tiny, Loc("AssetBrowser.ThumbnailSize.Tiny", "Tiny")},
    {AssetThumbnailSize::Small, Loc("AssetBrowser.ThumbnailSize.Small", "Small")},
    {AssetThumbnailSize::Medium, Loc("AssetBrowser.ThumbnailSize.Medium", "Medium")},
    {AssetThumbnailSize::Large, Loc("AssetBrowser.ThumbnailSize.Large", "Large")},
    {AssetThumbnailSize::XLarge, Loc("AssetBrowser.ThumbnailSize.XLarge", "X Large")},
    {AssetThumbnailSize::Huge, Loc("AssetBrowser.ThumbnailSize.Huge", "Huge")}};

// 크기 검사가 찍는 화면이다(가장 작은 것과 가장 큰 것).
struct ThumbnailSizeCapture {
    AssetThumbnailSize size;
    StringView file;
};

constexpr ThumbnailSizeCapture ThumbnailSizeCaptures[] = {
    {AssetThumbnailSize::Tiny, "AssetThumbnailsTiny.ppm"},
    {AssetThumbnailSize::Huge, "AssetThumbnailsHuge.ppm"}};

} // namespace

void AssetBrowserView::AttachPreferences() noexcept {
    // 설정 문맥이 없으면(셸 밖 시험) 자기 값을 쓴다. 붙이지 못한 까닭은 붙이기가 로그에 남긴다.
    if (settingsContext_ != nullptr) {
        (void)preferences_.Attach(*settingsContext_, platform::PhysicalFileSystem());
    }
}

void AssetBrowserView::ChooseViewMode(AssetBrowserViewMode mode) noexcept {
    // 저장하지 못해도 이번 실행의 보기는 바뀐다(까닭은 쓰기가 로그에 남긴다).
    (void)preferences_.SetViewMode(mode);
    SetViewMode(mode);
}

void AssetBrowserView::ChooseThumbnailSize(AssetThumbnailSize size) noexcept {
    (void)preferences_.SetThumbnailSize(size);
    SetThumbnailSize(size);
}

void AssetBrowserView::SetThumbnailSize(AssetThumbnailSize size) noexcept {
    if (size == thumbnailSize_) {
        return;
    }

    // 맨 위에 보이던 타일이 바꾼 뒤에도 맨 위다.
    const double line =
        math::Floor(tiles_->ScrollOffset() / AssetTileMetricsOf(thumbnailSize_).Height());
    const usize top = static_cast<usize>(line) * tiles_->ItemsPerLine();
    thumbnailSize_ = size;
    ApplyTileSize();
    for (usize at = 0; at < tiles_->ChildCount(); ++at) {
        if (auto* row = ui::ElementCast<AssetBrowserAssetRow>(tiles_->ChildAt(at))) {
            row->ApplyThumbnailSize();
        }
    }

    if (top != 0 && top < shown_.Size()) {
        tiles_->SetScrollIntoViewAlignment(ui::ScrollIntoViewAlignment::Start);
        if (auto scrolled = tiles_->ScrollIndexIntoView(static_cast<uint32>(top)); !scrolled) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser scroll position could not be kept ({Error})",
                         ErrorCodeName(scrolled.Error()));
        }
    }
}

void AssetBrowserView::ApplyTileSize() noexcept {
    const AssetTileMetrics metrics = AssetTileMetricsOf(thumbnailSize_);
    auto sized = tiles_->SetTileWidth(metrics.Width(), false);
    if (sized) {
        sized = tiles_->SetRowHeight(metrics.Height());
    }

    if (!sized) {
        Log::Warning(LogAssetBrowser, "The Asset Browser tiles could not be resized ({Error})",
                     ErrorCodeName(sized.Error()));
    }
}

bool AssetBrowserView::ResizeByWheel(const ui::PointerEvent& event) noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (event.type != ui::PointerEventType::Wheel || event.wheel == 0.0f || app == nullptr ||
        !app->IsControlDown(event.userId) || mode_ != AssetBrowserViewMode::Tiles ||
        !tiles_->GetGeometry().Contains(event.position)) {
        return false;
    }

    ChooseThumbnailSize(StepThumbnailSize(thumbnailSize_, event.wheel > 0.0f ? 1 : -1));
    return true;
}

void AssetBrowserView::AddThumbnailMenu(ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    menu.BeginSection(ThumbnailsSectionText);
    menu.AddSubMenu(
        ThumbnailSizeText, ui::MenuFill::CreateLambda([self](ui::MenuBuilder& sizes) noexcept {
            for (const ThumbnailSizeChoice& choice : ThumbnailSizeChoices) {
                const AssetThumbnailSize size = choice.size;
                sizes.AddEntry(
                    choice.label,
                    {.execute = Delegate<void()>::CreateLambda(
                         [self, size]() noexcept { self->ChooseThumbnailSize(size); }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [self]() noexcept { return self->mode_ == AssetBrowserViewMode::Tiles; }),
                     .isChecked = Delegate<bool()>::CreateLambda(
                         [self, size]() noexcept { return self->thumbnailSize_ == size; }),
                     .check = ui::MenuCheckKind::Radio});
            }

            return Result<void>::Success();
        }),
        {.toolTip = Text(ThumbnailSizeToolTipText)});
}

bool AssetBrowserView::CheckThumbnailSizes(const PanelSelfCheckContext& context) noexcept {
    const AssetThumbnailSize before = thumbnailSize_;
    bool passed = true;
    for (const ThumbnailSizeCapture& capture : ThumbnailSizeCaptures) {
        SetThumbnailSize(capture.size);
        // 크기를 바꾼 배치와 그 그리기다.
        if (!context.drawFrames.Execute() || !context.capture.Execute(capture.file)) {
            Log::Error(LogAssetBrowser,
                       "Shell self-test check failed: the resized tiles were not captured to "
                       "{File}",
                       capture.file);
            passed = false;
        }

        const bool isCaptioned = AssetTileMetricsOf(capture.size).hasCaption;
        for (usize at = 0; at < tiles_->ChildCount(); ++at) {
            const auto* row = ui::ElementCast<AssetBrowserAssetRow>(tiles_->ChildAt(at));
            if (row != nullptr && row->HasVisibleCaption() != isCaptioned) {
                Log::Error(LogAssetBrowser,
                           "Shell self-test check failed: the tile names do not follow the "
                           "thumbnail size {Size}",
                           static_cast<uint32>(capture.size));
                passed = false;
                break;
            }
        }
    }

    SetThumbnailSize(before);
    return passed;
}

} // namespace rocks::editor
