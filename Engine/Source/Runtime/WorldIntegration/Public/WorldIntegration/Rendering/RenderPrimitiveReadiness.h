#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

// 렌더 프리미티브 하나를 지금 그릴 수 있는가다.
enum class RenderPrimitiveReadinessState : uint8 {
    // 장면에 없다: null이거나 지운 id다. 숨긴 컴포넌트는 id가 없다.
    NotInScene,
    // 메시, 머티리얼, 셰이더, 텍스처나 렌더러의 받아들임을 기다린다.
    Waiting,
    // 다음 프레임에 그릴 수 있다. 새 모습을 기다리는 동안 앞 모습이 화면에 있어도 이것이다.
    Drawn,
    // 더 올 것이 없다. 메시가 없거나 비었으면 error가 None이고, 준비하지 못했으면 까닭이 있다.
    Unavailable
};

// RenderSceneSubsystem::PrimitiveReadiness의 답이다(Docs/Design/Terrain 6.8.8절). 컷 전에 심은
// 풀처럼 화면 밖에서 미리 준비한 물체가 그려질 때까지 기다리는 데 쓴다.
//
// 사용 예:
//   const RenderPrimitiveId id{mesh.RenderPrimitiveSlot()};
//   const RenderPrimitiveReadiness ready = scene->PrimitiveReadiness(id);
//   if (!ready.IsSettled()) { return; }                    // 다음 Tick에 다시 묻는다
//   if (ready.error != ErrorCode::None) { Report(ready.error); }
struct RenderPrimitiveReadiness {
    RenderPrimitiveReadinessState state = RenderPrimitiveReadinessState::NotInScene;
    // 컴포넌트가 바라는 모습을 준비하지 못한 까닭이다. Drawn이어도 앞 모습으로 그리는 중이거나, LOD
    // 목록을 만들지 못했거나, Polyte의 대체 머티리얼을 쓰지 못하면 있다. 메모리가 모자랐던 것은
    // 다음 프레임에 다시 하고, 되면 없어진다.
    ErrorCode error = ErrorCode::None;
    // 준비하지 못한 머티리얼 자리를 엔진 기본 머티리얼로 그린다. 원래 머티리얼이 없는 자리는 세지
    // 않는다. Drawn일 때만 본다.
    bool usesDefaultMaterial = false;
    // 렌더러가 LOD를 고르는 물체(인스턴스 묶음 등)가 준비된 LOD만으로 그리고 있고, 나머지가 오는
    // 중이다. Drawn일 때만 본다.
    bool lodsPending = false;
    // Polyte 메시가 대신 쓸 머티리얼을 기다리며 원래 머티리얼이나 앞의 대체로 그린다. 준비되면
    // 모습이 바뀐다. Drawn일 때만 본다.
    bool overridesPending = false;

    // 준비가 끝났는가다. 이번에 준비하지 못한 것도 참이다. 메모리가 모자랐던 것은 다음 프레임에
    // 다시 하므로 뒤에 다시 물으면 답이 바뀔 수 있다. 장면에 없는 것은 기다릴 것이 있는지 알 수
    // 없어 거짓이다.
    bool IsSettled() const noexcept {
        return state == RenderPrimitiveReadinessState::Unavailable ||
               (state == RenderPrimitiveReadinessState::Drawn && !lodsPending && !overridesPending);
    }
};

} // namespace rocks
