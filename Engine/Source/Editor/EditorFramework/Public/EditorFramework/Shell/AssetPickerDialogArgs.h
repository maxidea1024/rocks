#pragma once

#include <EditorFramework/Shell/AssetPickerConfig.h>

#include <Core/Delegate.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 에셋 선택기 대화상자 요청이다(Docs/Design/RocksStrata 33.13절 4 — UE FOpenAssetDialogConfig).
// config의 onSelected·onConfirmed는 대화상자가 쓴다(채워도 무시한다). onChosen은 Open(또는 두 번
// 누르기·Enter)으로 닫힐 때 고른 id로, onCancelled는 Cancel·창 닫기로 닫힐 때 한 번 부른다.
//
// 사용 예(Open Level):
//   const TypeId levels[] = {GeneratedType<LevelAsset>::Id()};
//   AssetPickerDialogArgs args{.title = OpenLevelTitle,
//                              .config = {.types = levels,
//                                         .selection = AssetPickerSelectionMode::Single}};
//   args.onChosen = AssetPickerCallback::CreateLambda([](Span<const AssetId> ids) noexcept {});
//   (void)browsing.OpenAssetPicker(*anchor, Move(args));
struct AssetPickerDialogArgs {
    Text title{};
    AssetPickerConfig config{};
    AssetPickerCallback onChosen{};
    Delegate<void()> onCancelled{};
};

} // namespace rocks::editor
