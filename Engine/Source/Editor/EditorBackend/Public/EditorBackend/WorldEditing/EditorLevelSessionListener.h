#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditorLevelSession;

// 편집 레벨 세션 관찰자다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD60). 레벨을 열거나 닫을
// 때마다(세대가 오를 때) 불린다 — 화면(Outliner·창 제목)이 레벨·문서를 다시 잡는다. 문서 내용
// 변경은 문서 관찰자(DocumentListener)가 알린다. 콜백 안에서 세션을 열거나 닫지 않는다.
//
// 수명: EditorLevelSession::RemoveListener까지 산다.
//
// 사용 예:
//   class Outliner final : public EditorLevelSessionListener {
//       void OnLevelChanged(EditorLevelSession& session) noexcept override { rebuild = true; }
//   };
//   (void)session.AddListener(outliner);
class EditorLevelSessionListener {
public:
    virtual void OnLevelChanged(EditorLevelSession& session) noexcept = 0;

    // 열린 레벨을 곧 놓는다(51장 STD333 — UE 맵 읽기 앞의 DeactivateAllModes 자리). 문서, 기록부,
    // World, 편집 World 서비스가 모두 살아 있다. 저장 물음은 이미 끝났으므로 문서를 새로 편집하지
    // 않는다. 안에서 레벨을 열거나 닫으면 Fatal이다. 세션이 부서질 때도 불린다. 기본은 아무 일도
    // 없다.
    virtual void OnLevelClosing(EditorLevelSession& session) noexcept {
        (void)session;
    }

    // objects(Actor나 컴포넌트)에 화면을 맞춰 달라는 요청이다(EditorLevelSession::RequestFrame —
    // 레벨 viewport가 받는다). objects는 부르는 동안만 유효하다. 기본은 아무것도 하지 않는다.
    virtual void OnFrameRequested(EditorLevelSession&, Span<const ObjectHandle>) noexcept {
    }

    // objects의 속성을 보여 달라는 요청이다(EditorLevelSession::RequestInspect — 잠기지 않은
    // Inspector가 받는다). 비었으면 레벨 선택으로 돌아간다. objects는 부르는 동안만 유효하다.
    // 기본은 아무것도 하지 않는다.
    virtual void OnInspectRequested(EditorLevelSession&, Span<const ObjectHandle>) noexcept {
    }

protected:
    ~EditorLevelSessionListener() = default;
};

} // namespace rocks::editor
