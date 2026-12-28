#pragma once

#include <Core/Error.h>

namespace rocks::detail {

// 비동기 충돌의 시험 접점이다(Docs/Design/DynamicMesh 4.8절). 제품 코드는 걸지 않는다. 작업이 도는
// 때를 시간에 기대지 않고 정하고, 자연히 나지 않는 실패를 낸다.
//
// 사용 예:
//   RuntimeCollisionCookTestHooks hooks;
//   hooks.failCook = ErrorCode::OutOfMemory;
//   SetCookHooksForTesting(&hooks);
//   ...
//   SetCookHooksForTesting(nullptr);
struct RuntimeCollisionCookTestHooks {
    // 작업 스레드가 형상을 만들기 전에 context로 부른다.
    void (*beforeCook)(void* context) noexcept = nullptr;
    void* context = nullptr;
    // None이 아니면 형상을 만드는 대신 이 오류로 끝난다.
    ErrorCode failCook = ErrorCode::None;
    // None이 아니면 작업을 보내는 대신 이 오류다.
    ErrorCode failSubmit = ErrorCode::None;
};

// 다음에 보내는 작업부터 쓴다. null이면 끈다. hooks는 그것으로 보낸 작업이 끝날 때까지 살아 있어야
// 한다.
// 스레드: 게임 스레드 전용이다.
ROCKS_PROCEDURALMESH_API void
SetCookHooksForTesting(const RuntimeCollisionCookTestHooks* hooks) noexcept;

} // namespace rocks::detail
