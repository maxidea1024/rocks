#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorAssets.h"

#include "../EditorAudioLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EditAssetText = Loc("AudioInspector.EditAsset", "Edit Asset");
constexpr TextLiteral ShowInBrowserText =
    Loc("AudioInspector.ShowInAssetBrowser", "Show in Asset Browser");

AssetId LastOf(const Array<AssetId>& assets) noexcept {
    return assets.IsEmpty() ? AssetId{} : assets[assets.Size() - 1];
}

} // namespace

AudioInspectorAssets::AudioInspectorAssets(Allocator& allocator,
                                           const AudioInspectorViewArgs& args) noexcept
    : allocator_(allocator), session_(args.assets), kinds_(args.kinds), browsing_(args.browsing) {
}

bool AudioInspectorAssets::CanOpen(AssetId asset) const noexcept {
    if (asset.IsNull() || session_ == nullptr || !session_->IsOpen() || kinds_ == nullptr) {
        return false;
    }

    const AssetIndex* index = session_->Packages().Index();
    auto entry = index != nullptr ? index->FindById(asset)
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    return entry && kinds_->CanOpen(entry.Value()->type);
}

void AudioInspectorAssets::Open(AssetId asset) noexcept {
    if (!CanOpen(asset)) {
        return;
    }

    // 여는 동안 색인이 바뀔 수 있어 종류를 먼저 옮겨 적는다.
    const TypeId type = session_->Packages().Index()->FindById(asset).Value()->type;
    if (auto opened = kinds_->Open(type, asset); !opened) {
        Log::Error(LogEditorAudio, "Asset {Asset} could not be opened ({Error})", asset,
                   ErrorCodeName(opened.Error()));
    }
}

void AudioInspectorAssets::Show(const Array<AssetId>& assets) noexcept {
    Array<AssetId> once(allocator_);
    for (const AssetId asset : assets) {
        if (!once.Contains(asset)) {
            (void)once.TryPushBack(asset);
        }
    }

    if (once.IsEmpty() || browsing_ == nullptr) {
        return;
    }

    if (auto shown = browsing_->ShowAssets(once.View()); !shown) {
        Log::Warning(LogEditorAudio, "The assets could not be shown in the Asset Browser ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void AudioInspectorAssets::AddEntries(ui::MenuBuilder& menu,
                                      const AudioInspectorAssetSelection& selection) noexcept {
    AudioInspectorAssets* self = this;
    const AudioInspectorAssetSelection* selected = &selection;
    menu.AddEntry(Text(EditAssetText),
                  {.execute = Delegate<void()>::CreateLambda([self, selected]() noexcept {
                       self->Open(LastOf(selected->SelectedAssets()));
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([self, selected]() noexcept {
                       return self->CanOpen(LastOf(selected->SelectedAssets()));
                   })});
    menu.AddEntry(Text(ShowInBrowserText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, selected]() noexcept { self->Show(selected->SelectedAssets()); }),
                   .canExecute = Delegate<bool()>::CreateLambda([self, selected]() noexcept {
                       return self->CanShow() && !selected->SelectedAssets().IsEmpty();
                   })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
