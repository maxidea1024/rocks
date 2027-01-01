#pragma once

namespace rocks::editor {

class EditorLevelSession;

// 편집 레벨 세션 관찰자다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD60). 레벨을 열거나 닫을
// 때마다(세대가 오를 때) 불린다 — 레벨 파일에 묶인 화면(창 제목·World Settings)이 레벨·문서를 다시
// 잡는다. World를 보여 주는 패널은 EditorWorldSourceListener로 듣는다. 문서 내용 변경은 문서
// 관찰자(DocumentListener)가 알린다. 콜백 안에서 세션을 열거나 닫지 않는다.
//
// 수명: EditorLevelSession::RemoveListener까지 산다.
//
// 사용 예:
//   class WindowTitle final : public EditorLevelSessionListener {
//       void OnLevelChanged(EditorLevelSession& session) noexcept override { stale = true; }
//   };
//   (void)session.AddListener(title);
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

    // 열린 레벨의 읽기 전용이 풀렸다(EditorLevelSession::RemoveSkippedObjects). 레벨과 문서는
    // 그대로다. IsReadOnly()를 기억해 둔 화면이 다시 묻는다. 기본은 아무 일도 없다.
    virtual void OnLevelReadOnlyChanged(EditorLevelSession& session) noexcept {
        (void)session;
    }

protected:
    ~EditorLevelSessionListener() = default;
};

} // namespace rocks::editor
