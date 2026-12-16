#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class EditorWorldServices;

// 편집 World 서비스 등록 하나의 손잡이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4).
// 기능 모듈이 Startup에서 받아 쥐고 Shutdown에서 놓는다(Reset 또는 소멸). 놓으면 편집 World가 열려
// 있을 때 그 서비스의 ended를 바로 부르고 목록에서 뺀다. 옮길 수 있고 복사할 수 없다.
//
// 수명: 서비스 목록(EditorWorldServices — 셸 모듈 수명)보다 먼저 놓아야 한다(남은 등록이 있으면
// 목록 소멸이 Fatal이다). 기능 모듈이 셸 모듈에 의존하므로 모듈 종료 순서가 이를 지킨다. 소유
// 스레드에서만 쓴다. 서비스 콜백 안에서 놓으면 Fatal이다.
class ROCKS_EDITORBACKEND_API EditorWorldServiceToken {
public:
    EditorWorldServiceToken() noexcept = default;
    EditorWorldServiceToken(EditorWorldServiceToken&& other) noexcept;
    EditorWorldServiceToken& operator=(EditorWorldServiceToken&& other) noexcept;
    EditorWorldServiceToken(const EditorWorldServiceToken&) = delete;
    EditorWorldServiceToken& operator=(const EditorWorldServiceToken&) = delete;
    ~EditorWorldServiceToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return services_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class EditorWorldServices;

    // 등록이 없음을 뜻하는 handle이다(목록은 이보다 큰 값부터 준다).
    static constexpr uint64 NoHandle = 0;

    EditorWorldServiceToken(EditorWorldServices& services, uint64 handle) noexcept
        : services_(&services), handle_(handle) {
    }

    EditorWorldServices* services_ = nullptr;
    uint64 handle_ = NoHandle;
};

} // namespace rocks::editor
