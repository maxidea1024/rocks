#pragma once

#include "../LevelScript/LevelScriptUses.h"
#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorWorldSource;

// 레벨에서 고른 것을 지우는 명령이다. 레벨 viewport, Modes 패널, Outliner가 하나씩 가진다. 지울
// Actor를 레벨 스크립트가 가리키면 먼저 묻는다(Docs/Design/LevelScript 11.10절 "지우기 경고", UE
// SDeleteReferencedActorDialog). 저장을 막을 참조(SoftEntityId)는 지우는 것과 같은 실행 취소로
// 비운다. 실패는 Warning으로 남긴다. UI 스레드 전용이다. 이 객체를 놓으면 창을 닫고 지우지 않는다.
//
// 사용 예:
//   deletion_.Run({.source = worldSource_, .from = *this, .shaper = shaper_});
class LevelDeletion final {
public:
    // 묻는 창에 적는 자리의 최대 수다. 나머지는 수만 적는다.
    static constexpr usize MaxListedUses = 10;

    // 고른 것을 지우는 명령이다.
    using DeleteFunction = Delegate<CommandResult(const OutlinerEditTarget&)>;

    struct Args {
        // 이 객체보다 오래 산다.
        EditorWorldSource& source;
        // 물을 때 이 요소가 붙은 창 위에 뜬다.
        const ui::Element& from;
        SharedPtr<ui::TextShaper> shaper{};
        // 비면 LevelSelection::Delete다.
        DeleteFunction run{};
    };

    explicit LevelDeletion(Allocator& allocator) noexcept;
    ~LevelDeletion() noexcept;

    LevelDeletion(const LevelDeletion&) = delete;
    LevelDeletion& operator=(const LevelDeletion&) = delete;

    // 고른 것을 지우거나 묻는다. 이미 묻는 중이면 아무 일도 없다. 읽지 못한 참조가 있으면 가리키는
    // 자리를 찾지 못했어도 묻는다. 창을 띄우지 못하면 지우지 않는다.
    void Run(Args&& args) noexcept;

    // 묻는 창을 답 없이 닫는다.
    void Close() noexcept;

    // 열린 묻는 창이다. 묻는 중이 아니면 null이다.
    ui::CustomDialog* Dialog() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeContent(World& world,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               Span<const LevelScriptUse> uses,
                                               bool isComplete) const noexcept;
    Result<void> Ask(Args&& args, const OutlinerEditTarget& target, Span<const LevelScriptUse> uses,
                     bool isComplete) noexcept;
    void HandleClosed(int32 button) noexcept;
    void Delete(const OutlinerEditTarget& target, Span<const LevelScriptUse> uses,
                const DeleteFunction& run) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::CustomDialog> dialog_;
    // 물은 때의 대상과 고른 것이다. 답이 왔을 때 달라졌으면 지우지 않는다.
    EditorWorldSource* source_ = nullptr;
    DocumentId document_{};
    uint64 revision_ = 0;
    Array<ObjectHandle> selected_;
    DeleteFunction run_{};
};

} // namespace rocks::editor
