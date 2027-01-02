#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Object/AssetId.h>

namespace rocks::ui {
class CommandList;
}

namespace rocks::editor {

class EditorLevelSession;
class ShellExitPrompts;
class ShellSaveContent;

// 셸의 폴더 저장 구현이다(Docs/Design/RocksStrata 36장 36.3절 13 — ShellContentSaving). 에셋
// 패키지는 Save Content 물음의 행 목록·저장(ShellSaveContent — 실패 대화상자 포함), 레벨은 편집
// 레벨 세션의 dirty·경로와 saveLevel(셸은 ShellLevels::SaveLevel — 저장 실패 대화상자 포함)로 한다.
// 저장 물음(ConfirmSaveDirty)은 저장 물음 사슬(ShellExitPrompts::ConfirmSave)에 넘긴다.
//
// 사용 예(셸):
//   ShellFolderSaving folderSaving(allocator, assetEditing.IsStarted() ? &saveContent : nullptr,
//                                  levels.Session(), ShellFolderSaving::SaveLevelCallback::
//                                      CreateLambda([&levels]() noexcept { return
//                                      levels.SaveLevel(); }));
//   folderSaving.SetPrompts(&exits);
//   PanelServices{..., .saving = &folderSaving, ...};
//
// 수명: content·level·prompts는 이 객체보다 오래 산다. content가 null이면 에셋 패키지는 없다(에셋
// 편집이 시작되지 않은 셸). saveLevel이 묶이지 않았으면 dirty 레벨 저장은 Error와 거짓이다.
// prompts가 없으면 ConfirmSaveDirty는 Error와 함께 next를 부르지 않는다. UI 스레드 전용이다.
class ShellFolderSaving final : public ShellContentSaving {
public:
    // 열린 레벨을 저장한다(실패는 대화상자를 띄우고 거짓).
    using SaveLevelCallback = Delegate<bool()>;

    ShellFolderSaving(Allocator& allocator, ShellSaveContent* content,
                      const EditorLevelSession& level, SaveLevelCallback&& saveLevel) noexcept;

    // BindCommands로 얹은 동작을 뗀다.
    ~ShellFolderSaving() noexcept override;

    ShellFolderSaving(const ShellFolderSaving&) = delete;
    ShellFolderSaving& operator=(const ShellFolderSaving&) = delete;

    bool HasDirtyUnder(Span<const StringView> folders) const noexcept override;
    bool SaveUnder(Span<const StringView> folders) noexcept override;
    bool SaveAssets(Span<const AssetId> assets) noexcept override;
    void ConfirmSaveDirty(Continuation&& next) noexcept override;

    // File › Save All과 Choose Files to Save...의 동작을 commands(Strata.MainFrame 목록)에 얹는다.
    // commands는 이 객체보다 오래 산다. 오류: 이미 얹었으면 AlreadyExists, 할당 실패.
    Result<void> BindCommands(ui::CommandList& commands) noexcept;
    // 바뀐 에셋 패키지와 레벨을 묻지 않고 모두 저장한다(결과와 실패 처리는 SaveUnder와 같다).
    bool SaveAll() noexcept;

    // ConfirmSaveDirty가 쓰는 저장 물음 사슬이다(null이면 뗀다).
    void SetPrompts(ShellExitPrompts* prompts) noexcept {
        prompts_ = prompts;
    }

private:
    // folders 아래 dirty 에셋 패키지 id를 assets에, 저장할 dirty 레벨이 그 아래인지를 level에,
    // 그 아래 dirty 레벨이 읽기 전용이라 빠졌는지를 readOnlyLevel에 둔다.
    // 오류: 행 목록의 오류(할당 실패·경로 해석), 열린 레벨의 경로를 찾지 못함(NotFound).
    Result<void> Collect(Span<const StringView> folders, Array<AssetId>& assets, bool& level,
                         bool& readOnlyLevel) const noexcept;

    // 열린 레벨을 저장한다(저장 길이 없으면 Error와 거짓).
    bool SaveLevel() noexcept;

    Allocator& allocator_;
    ShellSaveContent* content_ = nullptr;
    const EditorLevelSession& level_;
    SaveLevelCallback saveLevel_;
    ShellExitPrompts* prompts_ = nullptr;
    ui::CommandList* commands_ = nullptr;
};

} // namespace rocks::editor
