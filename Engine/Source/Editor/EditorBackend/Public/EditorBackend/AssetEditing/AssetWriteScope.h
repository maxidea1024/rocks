#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>

// 에셋 세션의 쓰기 구간이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md STD44). 세션이
// BeginWrite로 주고, 살아 있는 동안 프로젝트 쓰기 잠금을 쥔다. 구간은 겹칠 수 있다 — 바깥 구간이
// 잠금을 잡고(감시를 한 번 Pump), 마지막 구간이 닫힐 때 색인 캐시를 쓰고 잠금을 놓는다. 같은
// 프로세스에서 다른 잠금 객체로 잡지 않고 모두 이 구간을 쓴다(조작·되돌리기·에셋 문서 저장).
//
// 사용 예:
//   auto scope = session.BeginWrite();
//   if (!scope) { /* Busy — 쿠킹·명령이 프로젝트를 잠갔다 */ }
//   (void)session.Packages().Save(id, scope.Value().Lock(), options);
//
// 수명: 세션보다 먼저 끝나야 한다(세션 Close는 열린 구간이 있으면 Error를 남기고 잠금을 놓는다 —
// 그 뒤 다시 연 세션에서 옛 구간이 끝나도 새 구간의 깊이를 줄이지 않는다).
// 게임 스레드 전용이다.
namespace rocks::editor {

class EditorAssetSession;

class ROCKS_EDITORBACKEND_API AssetWriteScope {
public:
    AssetWriteScope() noexcept = default;
    AssetWriteScope(AssetWriteScope&& other) noexcept;
    AssetWriteScope& operator=(AssetWriteScope&& other) noexcept;
    AssetWriteScope(const AssetWriteScope&) = delete;
    AssetWriteScope& operator=(const AssetWriteScope&) = delete;
    ~AssetWriteScope() noexcept;

    // 구간이 잠금을 쥐고 있는지다(옮겨 간 값·End 뒤는 거짓).
    bool IsActive() const noexcept {
        return session_ != nullptr;
    }

    // 세션의 쓰기 잠금이다(서비스·집합 쓰기 호출에 넘긴다). 활성 구간에서만 부른다.
    const AssetDatabaseLock& Lock() const noexcept;

    // 구간을 일찍 닫는다(여러 번 불러도 된다).
    void End() noexcept;

private:
    friend class EditorAssetSession;

    AssetWriteScope(EditorAssetSession& session, uint64 generation) noexcept
        : session_(&session), generation_(generation) {
    }

    EditorAssetSession* session_ = nullptr;
    // 구간을 연 세션 세대다(Close 뒤 다시 연 세션에서 옛 구간을 무시한다).
    uint64 generation_ = 0;
};

} // namespace rocks::editor
