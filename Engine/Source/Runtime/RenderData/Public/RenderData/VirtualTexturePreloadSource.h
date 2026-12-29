#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <RenderData/VirtualTexturePreload.h>

namespace rocks::render {

// 미리 부르기를 끝내는 쪽이 갖는 것이다. 게임 lane의 보내는 곳, packet, 렌더러가 SharedPtr로 나눠
// 갖는다. 마지막 소유자가 사라질 때까지 결과를 적지 않았으면 NotFound로 실패한다. 그래서 요청이
// 어디에서 버려져도(볼륨 제거, 장면 제거, 렌더러 종료) 게임이 끝없이 기다리지 않는다.
//
// 모든 함수가 인라인이라 내보내지 않는다. 이 헤더를 포함하는 cpp가 RenderData에 없어서, 내보낸다고
// 쓰면 DLL에 없는 함수를 찾는다.
//
// 스레드: 모든 함수를 아무 스레드에서나 부를 수 있다.
class VirtualTexturePreloadSource {
public:
    // preload는 null이 아니다.
    explicit VirtualTexturePreloadSource(SharedPtr<VirtualTexturePreload> preload) noexcept
        : preload_(Move(preload)) {
    }

    ~VirtualTexturePreloadSource() {
        Fail(ErrorCode::NotFound);
    }

    VirtualTexturePreloadSource(const VirtualTexturePreloadSource&) = delete;
    VirtualTexturePreloadSource& operator=(const VirtualTexturePreloadSource&) = delete;

    // 거짓이면 게임이 취소했거나 이미 끝났다.
    bool IsWaiting() const noexcept {
        return preload_->State() == VirtualTexturePreloadState::Waiting;
    }

    // 아래 둘은 Waiting일 때만 바꾼다.
    void Finish() noexcept {
        preload_->Settle(VirtualTexturePreloadState::Done, ErrorCode::None);
    }

    void Fail(ErrorCode error) noexcept {
        preload_->Settle(VirtualTexturePreloadState::Failed, error);
    }

private:
    SharedPtr<VirtualTexturePreload> preload_;
};

} // namespace rocks::render
