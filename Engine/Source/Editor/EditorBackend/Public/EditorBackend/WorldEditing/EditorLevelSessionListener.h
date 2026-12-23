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

    // objects(Actor나 컴포넌트)에 화면을 맞춰 달라는 요청이다(EditorLevelSession::RequestFrame —
    // 레벨 viewport가 받는다). objects는 부르는 동안만 유효하다. 기본은 아무것도 하지 않는다.
    virtual void OnFrameRequested(EditorLevelSession&, Span<const ObjectHandle>) noexcept {
    }

protected:
    ~EditorLevelSessionListener() = default;
};

} // namespace rocks::editor
