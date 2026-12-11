#pragma once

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

protected:
    ~EditorLevelSessionListener() = default;
};

} // namespace rocks::editor
