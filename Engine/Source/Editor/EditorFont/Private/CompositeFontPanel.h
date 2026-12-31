#pragma once

#include "CharacterBlockChoices.h"
#include "CompositeFontPanelContext.h"
#include "FrameUpdate.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Font/FontIssue.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class ActionButton;
class ScrollView;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditedFontFiles;
class FontFamilySection;

// 조합 글꼴 패널의 재료다. 포인터는 모두 Release까지 산다. chooseFile만 비어도 된다(파일 고르기
// 단추가 꺼진다).
struct CompositeFontPanelArgs {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    EditorPackageSet* packages = nullptr;
    EditedFontFiles* files = nullptr;
    // 문서의 Font 객체다.
    ObjectHandle font{};
    // 셰이퍼, 클립보드, 글자 크기, 에셋 칸의 서비스다.
    InspectorRowUi ui{};
    Delegate<void(const TypefaceEntryRef&)> chooseFile{};
};

// Font 창의 Composite Font 탭이다(Docs/Design/Font 17.5절 — UE SCompositeFontEditor). 기본
// typeface, 대체 typeface, 보조 typeface의 구역을 세로로 두고, 맨 아래에 보조 typeface를 더하는
// 단추를 둔다. 검사에 걸린 칸은 까닭을 보인다.
//
// 문서가 바뀌면 부르는 쪽이 Invalidate를 부른다. 패널은 다음 프레임에 바뀐 칸만 고친다.
//
// 사용 예:
//   auto panel = SharedPtr<CompositeFontPanel>::TryMake(allocator, allocator);
//   if (auto ready = panel.Value()->Initialize(Move(args)); !ready) { return ready; }
//   ...
//   panel.Value()->Invalidate();             // 문서나 글꼴이 쓰는 FontFace가 바뀌었을 때
//   panel.Value()->Release();                // 문서를 닫기 전
//
// 수명: 요소는 창이 더 쥘 수 있다(Release 뒤에는 아무 재료도 쓰지 않는다). 스레드: UI 스레드 전용.
class CompositeFontPanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(CompositeFontPanel, ui::StackPanel)

public:
    explicit CompositeFontPanel(Allocator& allocator) noexcept;
    ~CompositeFontPanel() noexcept override;

    // 패널을 짓고 지금 글꼴을 보인다. 오류: 재료가 모자람 InvalidArgument, 글꼴을 읽지 못함, 할당
    // 실패.
    Result<void> Initialize(CompositeFontPanelArgs&& args) noexcept;
    // 문서를 놓는다(두 번째는 아무것도 하지 않는다). 끌던 배율은 취소된다.
    void Release() noexcept;

    // 다음 프레임에 다시 맞춘다.
    void Invalidate() noexcept;
    // 지금 다시 맞춘다.
    void Refresh() noexcept;

    // entry가 읽은 때 그대로면 face를 바꾼다. 묻는 창을 거친 가져오기가 부른다. 오류: 그사이
    // entry가 바뀌었거나 사라졌음 NotFound, 놓은 뒤 NotReady, 읽기 전용 PermissionDenied, 편집의
    // 오류.
    Result<void> AssignFace(const TypefaceEntryRef& entry, ObjectHandle face) noexcept;

    // 지금 보이는 글꼴의 검사 결과다.
    Span<const FontIssue> Issues() const noexcept {
        return issues_.View();
    }

    // 패널의 부품이다(시험·self-test).
    usize SectionCount() const noexcept {
        return sections_.Size();
    }

    FontFamilySection* Section(usize index) const noexcept {
        return sections_[index].Get();
    }

    ui::ActionButton* AddFamilyButton() const noexcept {
        return addFamily_.Get();
    }

    ui::ScrollView* Scroll() const noexcept {
        return scroll_.Get();
    }

    // 기본 글꼴을 쓰는 글꼴이라는 안내다.
    const ui::TextLabel* DefaultStyleNote() const noexcept {
        return note_.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 다음에 맞출 때 이름을 고치기 시작할 칸이다.
    struct PendingRename {
        FontFamilyRef family{};
        uint32 entry = 0;
        bool isFamily = false;
        bool isWanted = false;
    };

    Result<void> BuildContext(CompositeFontPanelArgs&& args) noexcept;
    Result<void> BuildContent() noexcept;
    Result<void> SyncSections() noexcept;
    void StartPendingRename() noexcept;
    void AddFamily() noexcept;
    bool HasFaceErrors(ObjectHandle face) noexcept;
    Result<SharedPtr<const EditedFontFile>> OpenFace(ObjectHandle face) noexcept;

    Allocator& allocator_;
    FrameUpdate update_;
    CompositeFontPanelArgs args_{};
    CharacterBlockChoices blocks_;
    UniquePtr<CompositeFontEdits> edits_{};
    SharedPtr<CompositeFontPanelContext> context_{};
    SharedPtr<ui::ScrollView> scroll_{};
    SharedPtr<ui::StackPanel> column_{};
    SharedPtr<ui::StackPanel> families_{};
    SharedPtr<ui::TextLabel> note_{};
    SharedPtr<ui::ActionButton> addFamily_{};
    Array<SharedPtr<FontFamilySection>> sections_;
    Array<FontIssue> issues_;
    PendingRename rename_{};
    bool released_ = false;
};

} // namespace rocks::editor
