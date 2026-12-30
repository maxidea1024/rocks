#pragma once

#include <Base/Types.h>

// 에셋 조작 묶음이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a 2). 세션이
// BeginGroup으로 주고, 살아 있는 동안의 조작 단계는 기록 하나로 모인다(가장 바깥 묶음이 끝날 때
// 되돌리기 기록부에 들어간다 — 단계가 없으면 넣지 않는다). 묶음은 겹칠 수 있다. 열린 동안 세션
// Undo·Redo는 NotReady다.
//
// 사용 예(여러 개 삭제 — 중간에 실패하면 멈추고, 성공한 단계만 기록 하나로 남는다):
//   auto group = session.BeginGroup();
//   if (!group) { return; }
//   for (StringView path : paths) {
//       if (!session.Delete(path, mode, report, peers)) { break; }
//   }
//   group.Value().End();  // 또는 소멸
//
// 수명: 세션보다 먼저 끝나야 한다(세션 Close가 대기 단계를 버린다 — 그 뒤 다시 연 세션에서 옛
// 묶음이 끝나도 새 묶음을 닫지 않는다). 게임 스레드 전용이다.
namespace rocks::editor {

class EditorAssetSession;

class ROCKS_EDITORBACKEND_API AssetOperationGroup {
public:
    AssetOperationGroup() noexcept = default;
    AssetOperationGroup(AssetOperationGroup&& other) noexcept;
    AssetOperationGroup& operator=(AssetOperationGroup&& other) noexcept;
    AssetOperationGroup(const AssetOperationGroup&) = delete;
    AssetOperationGroup& operator=(const AssetOperationGroup&) = delete;
    ~AssetOperationGroup() noexcept;

    // 묶음이 열려 있는지다(옮겨 간 값·End 뒤는 거짓).
    bool IsActive() const noexcept {
        return session_ != nullptr;
    }

    // 묶음을 일찍 닫는다(여러 번 불러도 된다).
    void End() noexcept;

private:
    friend class EditorAssetSession;

    AssetOperationGroup(EditorAssetSession& session, uint64 generation) noexcept
        : session_(&session), generation_(generation) {
    }

    EditorAssetSession* session_ = nullptr;
    // 묶음을 연 세션 세대다(Close 뒤 다시 연 세션에서 옛 묶음을 무시한다).
    uint64 generation_ = 0;
};

} // namespace rocks::editor
