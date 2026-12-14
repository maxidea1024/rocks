#pragma once

#include <EditorFramework/Shell/PathPickerMode.h>

#include <Core/Delegate.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 경로 대화상자 결과다(OK로 닫힐 때 고른 논리 경로 — 호출 동안만 산다).
using PathDialogCallback = Delegate<void(StringView path)>;

// 경로 대화상자 요청이다(Docs/Design/RocksStrata 38장 세부 5 — UE SDlgPickPath·
// SDlgPickAssetPath). 문자열은 OpenPathDialog 동안만 빌린다.
//
// 사용 예(New Level):
//   ShellPathDialogArgs args{.title = Loc("Levels.Dialog.NewLevelTitle", "New Level"),
//                            .mode = PathPickerMode::AssetName,
//                            .defaultFolder = "/Game/Maps",
//                            .defaultName = "NewLevel"};
//   (void)browsing.OpenPathDialog(*anchor, args, PathDialogCallback::CreateLambda(
//                                                    [](StringView path) noexcept {}));
struct ShellPathDialogArgs {
    Text title{};
    PathPickerMode mode = PathPickerMode::Folder;
    StringView defaultFolder{};
    StringView defaultName{};
};

} // namespace rocks::editor
