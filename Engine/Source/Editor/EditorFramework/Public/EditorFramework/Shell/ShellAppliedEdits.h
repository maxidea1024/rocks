#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/AssetShownState.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetEditing;
class ShellUnsavedEdits;

// 적용해야 레벨에 보이는 편집기(머티리얼·머티리얼 함수)가 쓰는 셸 서비스다(Docs/Design/
// MaterialEditor 12.4절). 에셋마다 적용한 상태를 떠 두었다가 되돌리고, 화면에 보이는 일은
// ShellUnsavedEdits에 시킨다. 편집기는 AssetEditorArgs::appliedEdits로 받는다.
//
// 수명: 생성자 인자와 이 객체가 모든 AppliedEditsHold보다 오래 산다. 셸 UI 스레드 전용이다.
//
// 사용 예: AppliedEditsHold 참고.
class ROCKS_EDITORFRAMEWORK_API ShellAppliedEdits {
public:
    ShellAppliedEdits(Allocator& allocator, AssetEditing& editing,
                      ShellUnsavedEdits& edits) noexcept;
    ~ShellAppliedEdits() noexcept;

    ShellAppliedEdits(const ShellAppliedEdits&) = delete;
    ShellAppliedEdits& operator=(const ShellAppliedEdits&) = delete;

    // 열린 asset의 지금 상태를 적용한 상태로 붙잡고, 색인에 없는 id preview를 그 사본으로 만든다.
    // 에셋 하나는 한 번만 붙잡는다. 오류: 화면 갱신이 켜지지 않았으면(사람 없는 실행) NotReady,
    // 열리지 않은 에셋 NotFound, 이미 붙잡았으면 AlreadyExists, 할당 실패. 적용한 상태를 뜨지
    // 못하면 Error 로그를 남기고 성공한다 — 그때 Revert가 실패한다.
    Result<AppliedEditsHold> Hold(AssetId asset, AssetId preview, bool live) noexcept;

    // viewport가 보이는 asset이 지금 문서와 같은가다. 붙잡지 않은 에셋도 묻는다(메시 편집기 등).
    // 화면의 번호로 문서를 고치는 명령이 부른다:
    //   if (args.appliedEdits->ShownState(mesh) == AssetShownState::Current) { ... }
    AssetShownState ShownState(AssetId asset) const noexcept;

    // 저장된 에셋의 적용한 상태를 저장한 상태로 옮긴다. 셸이 프레임마다 ShellUnsavedEdits::Tick
    // 앞에서 부른다.
    void Tick() noexcept;

private:
    friend class AppliedEditsHold;

    // 붙잡은 에셋 하나다.
    struct Entry {
        AssetId asset;
        ObjectCapture applied;
        // applied를 뜬 때의 저장 수다.
        uint64 saves = 0;
    };

    Entry* Find(AssetId asset) noexcept;
    // 지금 상태를 entry에 뜬다. 실패하면 Error를 남기고 비운다.
    void Capture(Entry& entry) noexcept;
    Result<void> Apply(AssetId asset) noexcept;
    Result<void> Revert(AssetId asset, StringView title) noexcept;
    void Release(AssetId asset) noexcept;

    AssetEditing& editing_;
    ShellUnsavedEdits& edits_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
