#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>

namespace rocks::editor {

// 셸 에셋 세션의 색인 revision이 바뀌었음을 패널에 알린다(Docs/Design/RocksStrata 22.2절 STD45 —
// UE 에셋 Registry의 OnAssetAdded·OnAssetRemoved 같은 통지를 revision 하나로 묶었다). 셸이 프레임
// 맨 앞에서 세션을 Tick한 뒤 revision이 바뀌었으면 Publish한다. 패널은 만들 때 구독하고 부서질 때
// 해제한다. 소유 스레드(UI 스레드)에서만 쓴다.
//
// 사용 예(패널):
//   auto handle = events.Subscribe(ShellAssetEvents::Listener::CreateLambda(
//       [this](uint64 revision) noexcept { Rebuild(revision); }));
//   ...  // 소멸자
//   events.Unsubscribe(handle.Value());
//
// 수명: 구독자는 해제 전까지 살아야 한다. 이 객체는 모든 패널보다 오래 산다.
class ROCKS_EDITORFRAMEWORK_API ShellAssetEvents {
public:
    using Listener = Delegate<void(uint64)>;

    explicit ShellAssetEvents(Allocator& allocator) noexcept;
    ShellAssetEvents(const ShellAssetEvents&) = delete;
    ShellAssetEvents& operator=(const ShellAssetEvents&) = delete;

    // listener를 더하고 해제 손잡이를 돌려준다(0은 쓰지 않는다). 오류: 묶이지 않은 listener
    // InvalidArgument, 할당 실패 OutOfMemory.
    Result<uint64> Subscribe(Listener&& listener) noexcept;

    // 손잡이의 listener를 뺀다(모르는 손잡이는 무시). Publish 안에서 불러도 된다(그 차례가 아직이면
    // 불리지 않는다).
    void Unsubscribe(uint64 handle) noexcept;

    // revision이 마지막으로 알린 값과 다르면 모든 listener에 알린다(셸이 부른다).
    void Publish(uint64 revision) noexcept;

    // 마지막으로 알린 revision이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    struct Entry {
        uint64 handle = 0;
        Listener listener;
    };

    void Compact() noexcept;

    Array<Entry> entries_;
    // Publish 안에서 더한 listener다(알리는 동안 entries_를 늘리지 않는다 — 실행 중인 delegate가
    // 옮겨지지 않게). Publish가 끝나면 entries_로 옮긴다.
    Array<Entry> pending_;
    uint64 nextHandle_ = 1;
    uint64 revision_ = 0;
    bool publishing_ = false;
    bool removed_ = false;
};

} // namespace rocks::editor
