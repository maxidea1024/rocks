#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

namespace rocks::render {

// 렌더러에 맡긴 일의 상태다.
enum class RenderRequestState : uint8 {
    // 하는 중이거나 시작하지 않았다.
    Waiting,
    // 끝났다.
    Done,
    // 하지 못했다. RenderRequest::Error가 까닭이다.
    Failed,
    Cancelled
};

// 게임 lane이 렌더러에 맡기고 끝났는지 물어보는 일 하나의 상태다. 게임은 이것을 갖고, 하는 쪽은
// RenderRequestSource를 갖는다. 한 번 끝나면 바뀌지 않는다. 무엇을 하는 일이고 Error가 무엇을
// 뜻하는지는 요청의 종류마다 이름을 붙인 곳(VirtualTexturePreload, RenderMeshPrepare)에 적는다.
//
// 스레드: 모든 함수를 아무 스레드에서나 부를 수 있다.
class ROCKS_RENDERDATA_API RenderRequest {
public:
    RenderRequest() noexcept = default;

    RenderRequest(const RenderRequest&) = delete;
    RenderRequest& operator=(const RenderRequest&) = delete;

    RenderRequestState State() const noexcept;

    // Failed의 까닭이다. 아니면 None이다.
    ErrorCode Error() const noexcept;

    // 그만 기다린다. 끝난 요청이면 무동작이다.
    void Cancel() noexcept;

private:
    friend class RenderRequestSource;

    // Waiting일 때만 바꾼다.
    void Settle(RenderRequestState state, ErrorCode error) noexcept;

    // 낮은 8비트가 상태, 나머지가 오류다. 둘을 한 번에 바꾼다.
    platform::Atomic<uint32> value_{0};
};

} // namespace rocks::render
