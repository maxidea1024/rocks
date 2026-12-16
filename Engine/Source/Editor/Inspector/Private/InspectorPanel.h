#pragma once

#include "InspectorPreferencesUse.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorViewState.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 레벨이 없을 때 레벨 패널(Inspector·World Settings)이 보이는 글이다(29.4절 9 — Outliner 빈 글과
// 같은 글).
inline constexpr TextLiteral InspectorNoLevelText = Loc("Inspector.NoLevel", "No level is open");

class EditDocument;
class EditorLevelSession;
class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorView;
struct PanelSelfCheckContext;

// 셸 Inspector 패널 내용이다(Docs/Design/RocksStrata 29장 STD107 — UE Details 탭). 열린 레벨
// 문서의 선택을 InspectorView에 넘긴다: 레벨이 없으면 "No level is open"(Outliner와 같은 글),
// 선택이 없으면 보기의 대상 없음 안내다. 레벨이 바뀌면(세션 통지) 새 문서의 선택을 구독하고 다시
// 묶는다. 쓰기는 레벨 세션의 편집 명령이다. 보기는 잠글 수 있고(잠기면 선택을 따르지 않는다 — 29장
// ST6d3a) 탭(Inspector·Inspector 2–4)마다 패널 하나다(viewId는 탭 패널 ID, state는 그 탭 기억 —
// ST6d3b).
class InspectorPanel final : public ui::Element,
                             private EditorLevelSessionListener,
                             private SelectionListener {
    ROCKS_UI_ELEMENT(InspectorPanel, ui::Element)

public:
    InspectorPanel(Allocator& allocator, EditorLevelSession& session,
                   SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                   const InspectorValueEditors& editors, const InspectorClassLayouts& layouts,
                   InspectorAssetContext assets, StringView viewId, InspectorViewState& state,
                   InspectorPreferences& preferences) noexcept;
    ~InspectorPanel() noexcept override;

    // 보기를 만들고 세션·선택을 구독한 뒤 지금 상태를 보인다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    // 사용자 설정을 셸 설정 문맥에 붙인다(31장 세부 12 — 이 내용이 부서질 때 놓는다). settings가
    // null이면 설정의 자기 값을 쓴다. Initialize 앞에 부른다.
    void AttachSettings(config::ConfigContext* settings) noexcept {
        preferencesUse_.Attach(preferences_, settings);
    }

    InspectorView* View() const noexcept {
        return view_.Get();
    }

    // 셸 self-test 검사다(29.5절): 레벨 상태와 보기가 맞는지, self-test 프로젝트면 레벨을 만들어
    // Actor 하나를 고르고 값을 바꿔 Transaction 제목·Undo·다시 보이기를 보고
    // 캡처(Inspector.ppm)한다. 실패마다 Error 로그다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override;

    void WatchSelection() noexcept;
    void Follow() noexcept;
    bool CheckLevelFlow(const PanelSelfCheckContext& context) noexcept;
    // 잠금 흐름이다(열린 레벨에서 보기가 Actor 하나를 보일 때 — 29장 ST6d3a).
    bool CheckLock() noexcept;
    // 게임 타입 검사다(30장 30.4절 9 ST7e2 — `--self-test-type`): 메모리 World에서 그 타입
    // Component를 보기에 놓아 필드 행을 보고 레벨 본문 메모리 왕복을 본다. 끝나면 보기를 레벨
    // 선택으로 되돌린다.
    bool CheckGameType(StringView toolName) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    const InspectorValueEditors& editors_;
    // 클래스 배치 등록부다(모듈이 쥔다 — 29장 ST6d 세부 2).
    const InspectorClassLayouts& layouts_;
    InspectorAssetContext assets_{};
    // 보기 식별자다(탭 패널 ID — 모듈 상수).
    StringView viewId_;
    // 보기 설정·펼침 기억이다(모듈이 탭마다 쥔다 — 29장 ST6c1 세부 8).
    InspectorViewState& state_;
    // 사용자 설정이다(모듈이 쥔다 — 29장 ST6d2c2 배율 잠금).
    InspectorPreferences& preferences_;
    InspectorPreferencesUse preferencesUse_;
    SharedPtr<InspectorView> view_;
    EditDocument* document_ = nullptr;
    uint64 requestId_ = 0;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
