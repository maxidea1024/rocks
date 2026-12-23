#include "AssetBrowserAssetRow.h"
#include "AssetBrowserView.h"

#include "../AssetBrowserLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <Platform/Clock.h>
#include <UiFramework/Lists/ListView.h>

// Asset Browser 본체의 썸네일 검사다(Docs/Design/RocksStrata 52.6절): 텍스처·정적 메시·머티리얼이
// 있는 엔진 폴더를 차례로 타일로 열고, 보이는 타일의 그림이 모두 다 나타나면 찍는다.
namespace rocks::editor {

namespace {

// 여는 폴더의 에셋 하나(비교 키)와 찍는 파일이다. 폴더의 에셋은 모두 썸네일이 있는 종류다.
struct ThumbnailCheckFolder {
    StringView asset;
    StringView capture;
};

constexpr ThumbnailCheckFolder ThumbnailCheckFolders[] = {
    {"engine/editor/sprites/s_pointlight", "AssetThumbnails.ppm"},
    {"engine/basicshapes/sphere", "AssetThumbnailMeshes.ppm"},
    {"engine/editor/preview/m_previewfloor", "AssetThumbnailMaterials.ppm"}};
// 처음 만들 때 쿠킹과 셰이더를 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double ThumbnailReadySeconds = 300.0;

// 화면에 놓인 타일 수와 그 가운데 그림이 다 나타난 수다.
struct ThumbnailCount {
    uint32 tiles = 0;
    uint32 shown = 0;
};

void CountThumbnails(const ui::Element& root, ThumbnailCount& out) noexcept {
    if (const auto* row = ui::ElementCast<AssetBrowserAssetRow>(&root)) {
        const AssetThumbnail* thumbnail = row->Thumbnail();
        ++out.tiles;
        out.shown += thumbnail != nullptr && thumbnail->ImageOpacity() >= 1.0f ? 1 : 0;
        return;
    }

    for (usize at = 0; at < root.ChildCount(); ++at) {
        CountThumbnails(*root.ChildAt(at), out);
    }
}

} // namespace

bool AssetBrowserView::CheckThumbnails(const PanelSelfCheckContext& context) noexcept {
    if (thumbnails_ == nullptr || !context.drawFrames.IsBound() || !context.capture.IsBound()) {
        Log::Info(LogAssetBrowser,
                  "The Asset Browser thumbnail check is skipped without a thumbnail service or "
                  "shell frames");
        return true;
    }

    bool passed = true;
    for (const ThumbnailCheckFolder& folder : ThumbnailCheckFolders) {
        passed = CheckThumbnailFolder(context, folder.asset, folder.capture) && passed;
    }

    return CheckThumbnailSizes(context) && passed;
}

bool AssetBrowserView::CheckThumbnailFolder(const PanelSelfCheckContext& context, StringView asset,
                                            StringView capture) noexcept {
    const uint32 found = model_.FindItemByKey(asset);
    if (found == AssetBrowserNoItem) {
        Log::Error(LogAssetBrowser,
                   "Shell self-test check failed: the asset {Asset} for the thumbnail check is "
                   "not indexed",
                   asset);
        return false;
    }

    Navigate(model_.ItemAt(found).folder, true);
    SetViewMode(AssetBrowserViewMode::Tiles);
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    ThumbnailCount count;
    do {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > ThumbnailReadySeconds || !context.drawFrames.Execute()) {
            Log::Error(LogAssetBrowser,
                       "Shell self-test check failed: only {Shown} of {Tiles} asset thumbnails "
                       "were shown next to {Asset}",
                       count.shown, count.tiles, asset);
            return false;
        }

        count = {};
        CountThumbnails(*AssetView(), count);
    } while (count.tiles == 0 || count.shown < count.tiles);

    if (!context.capture.Execute(capture)) {
        Log::Error(LogAssetBrowser,
                   "Shell self-test check failed: the asset thumbnails were not captured to {File}",
                   capture);
        return false;
    }

    return true;
}

} // namespace rocks::editor
