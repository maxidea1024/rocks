#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>
#include <SaveGame/SaveSlotStore.h>
#include <Task/DedicatedLane.h>
#include "SaveRequest.h"

namespace rocks {

// 저장 요청의 줄이다(Docs/Design/SaveGame.ko.md SV-D5·SV-D7). 저장소 일은 전용 IO 스레드가 받은
// 순서대로 하나씩 하고, 결과는 게임 스레드가 DeliverFinished로 받은 순서대로 전한다.
//
// 수명: allocator와 store는 이 객체보다 오래 산다. Start에 성공했으면 파괴 전에 Close한다.
// 스레드: 만든 게임 스레드에서만 부른다.
class ROCKS_SAVEGAME_API SaveRequestQueue {
public:
    SaveRequestQueue(Allocator& allocator, SaveSlotStore& store) noexcept;
    ~SaveRequestQueue();
    SaveRequestQueue(const SaveRequestQueue&) = delete;
    SaveRequestQueue& operator=(const SaveRequestQueue&) = delete;

    // IO 스레드를 연다. 오류는 DedicatedLane::Start와 같다. launch는 시험이 스레드 만들기 실패를
    // 넣는 자리다.
    Result<void> Start(DedicatedLaneLauncher launch = nullptr, void* context = nullptr) noexcept;

    // request를 줄 끝에 세운다. 오류: Start 전이나 Close 뒤는 ShuttingDown, 할당 실패. 실패하면
    // 요청은 실행되지 않고 콜백도 부르지 않는다.
    Result<void> Submit(SharedPtr<SaveRequest> request) noexcept;

    // 부르기 전에 끝나 있던 요청의 결과를 순서대로 전한다. 콜백이 새로 세운 요청의 결과는 다음
    // 호출이 전한다. 콜백 안에서 다시 부르면 아무것도 하지 않는다.
    void DeliverFinished() noexcept;

    // registry에 객체를 만들 요청에 바로 Cancelled를 전한다(World가 끝남).
    void CancelLoadsInto(const ObjectRegistry& registry) noexcept;

    // 지금까지 받은 일이 끝날 때까지 기다린다. 결과는 전하지 않는다. 오류: 열려 있지 않으면
    // ShuttingDown.
    Result<void> Flush() noexcept;

    // 새 요청을 막고, 시작하지 않은 읽기를 건너뛰고, 저장과 지우기를 끝까지 한 뒤 남은 결과를 모두
    // 전한다. 두 번 불러도 된다.
    Result<void> Close() noexcept;

    usize PendingCount() const noexcept {
        return pending_.Size();
    }

private:
    Allocator& allocator_;
    SaveSlotStore& store_;
    DedicatedLane lane_;
    // 결과를 전하지 않은 요청이다. 받은 순서다. IO 스레드가 쓰는 동안 요청을 붙잡는다.
    Array<SharedPtr<SaveRequest>> pending_;
    bool open_ = false;
    bool delivering_ = false;
};

} // namespace rocks
