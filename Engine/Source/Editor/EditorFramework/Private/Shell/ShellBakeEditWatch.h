#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class AssetEditing;
class EditorLevelSession;
class ShellTryoutState;

// 굽는 동안 열린 레벨을 고쳤는지와, 끝나지 않은 편집이 있는지 본다(Docs/Design/Ignis 14.20.9절).
//
// 예(셸 조명 굽기의 프레임마다):
//   if (watch.TakeEdited()) { session.NoteEdited(); }
//   session.SetEditing(watch.IsEditing());
//   (void)session.Update(world);
//
// 수명: levels와 tryout은 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellBakeEditWatch {
public:
    ShellBakeEditWatch(const EditorLevelSession& levels, const ShellTryoutState& tryout) noexcept
        : levels_(levels), tryout_(tryout) {
    }

    // 열린 에셋 문서의 끝나지 않은 편집도 본다. editing을 부수기 전에 null로 뗀다.
    void SetAssetEditing(const AssetEditing* editing) noexcept {
        assetEditing_ = editing;
    }

    // 지금까지 고친 것은 이미 안다고 둔다. 굽기를 시작한 뒤에 부른다.
    void Start() noexcept;

    // 문서를 거치지 않고 편집 World를 바꿨다고 알린다(Sparks 스크립트를 다시 읽음). 문서의 판은
    // 그대로라 이 객체가 스스로 알 수 없다. 다음 TakeEdited가 참이다.
    void NoteEdited() noexcept {
        isNoted_ = true;
    }

    // 앞에 부른 뒤로 레벨을 고쳤으면(편집, undo, redo, 다시 엶, NoteEdited) 참이다. 에셋을 고친
    // 것은 LightBakeSession이 스스로 안다.
    bool TakeEdited() noexcept;

    // 끌기나 Transaction이 열려 있거나 Tryout 중이면 참이다. 그동안의 World는 굽는 장면이 아니다.
    bool IsEditing() const noexcept;

private:
    const EditorLevelSession& levels_;
    const ShellTryoutState& tryout_;
    const AssetEditing* assetEditing_ = nullptr;
    // 마지막으로 본 레벨과 그 문서의 판이다.
    uint64 generation_ = 0;
    uint64 revision_ = 0;
    bool isNoted_ = false;
};

} // namespace rocks::editor
