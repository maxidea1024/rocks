#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigEdits;
class IkRigState;
class ShellAssetBrowsing;

// 메시가 없는 rig의 Hierarchy 탭에 놓는 초록 단추다(Docs/Design/IkRig 6.10절 — UE Import
// Hierarchy). 누르면 스켈레탈 메시를 고르는 목록이 열리고, 고르면 rig의 미리 보기 메시로 적는다. UI
// 스레드 전용이다.
//
// 사용 예:
//   auto button = SharedPtr<IkRigMeshButton>::TryMake(allocator, allocator);
//   (void)button.Value()->Initialize({.state = &state, .edits = &edits, .browsing = browsing,
//                                     .shaper = shaper});
class IkRigMeshButton final : public ui::MenuAnchor {
    ROCKS_UI_ELEMENT(IkRigMeshButton, ui::MenuAnchor)

public:
    // 포인터는 Release까지 산다.
    struct InitializeArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        // 비어 있으면 단추가 꺼진다.
        ShellAssetBrowsing* browsing = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    explicit IkRigMeshButton(Allocator& allocator) noexcept;
    ~IkRigMeshButton() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(InitializeArgs&& args) noexcept;
    // 열린 목록을 닫는다. 그 뒤에는 아무 일도 하지 않는다.
    void Release() noexcept;

    bool CanPick() const noexcept;
    // 메시를 적고 목록을 닫는다. 실패는 편집이 알린다.
    void Pick(Span<const AssetId> chosen) noexcept;

private:
    Result<SharedPtr<ui::Element>> MakePicker() noexcept;

    Allocator& allocator_;
    InitializeArgs args_{};
};

} // namespace rocks::editor
