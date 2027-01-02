#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

// 컴포넌트 하나를 지금 그릴 수 있는가다.
enum class RenderComponentReadinessState : uint8 {
    // 장면에 들 것이 없어 기다릴 것도 없다: 숨었거나, 등록이 풀렸거나, 그릴 메시가 없거나, 입자
    // 효과처럼 장면이 준비를 모르는 컴포넌트다.
    Excluded,
    // 장면에 들 것이지만 아직 그릴 수 없다. 방금 등록했거나, 숨김을 풀었거나, 메시, 머티리얼,
    // 셰이더를 기다린다.
    Waiting,
    // 다음 프레임에 그릴 수 있다. 대기 중인 것(PrimitiveComponent::IsRenderStandby)에서는 대기를
    // 끄면 다음 프레임에 그릴 수 있다는 뜻이다.
    Drawn,
    // 준비하지 못했고 더 올 것이 없다.
    Unavailable
};

// RenderSceneSubsystem::ComponentReadiness의 답이다(Docs/Design/Hlod 6.3절). 먼 곳의 대신과 실제
// 물체를 바꿔 보일 때처럼, 새로 보일 것이 준비된 뒤에 앞의 것을 숨기는 데 쓴다.
//
// 사용 예:
//   standIn.SetRenderStandby(true);
//   standIn.SetVisibility(true);
//   ...
//   if (scene->ComponentReadiness(standIn).IsSettled()) { standIn.SetRenderStandby(false); }
struct RenderComponentReadiness {
    RenderComponentReadinessState state = RenderComponentReadinessState::Excluded;
    // 준비하지 못한 까닭이다. Drawn이어도 일부를 준비하지 못했으면 있다
    // (RenderPrimitiveReadiness::error).
    ErrorCode error = ErrorCode::None;
    // 준비하지 못한 머티리얼 자리를 엔진 기본 머티리얼로 그린다. Drawn일 때만 본다.
    bool usesDefaultMaterial = false;
    // 나머지 LOD나 Polyte의 대체 머티리얼이 오는 중이다. Drawn일 때만 본다.
    bool lodsPending = false;
    bool overridesPending = false;
    // 지금의 관찰 지점에 필요한 텍스처 mip이 아직 다 올라오지 않았다. 필요한 수는 메모리 예산을
    // 나눈 뒤의 것이고, 읽지 못한 mip은 기다리지 않는다. 대기 중인 것에만 채운다.
    bool texturesPending = false;

    // 준비가 끝났는가다. 가장 자세한 모습까지 왔다는 뜻은 아니다: Polyte 메시의 세부 page는 그려진
    // 뒤에 요청하므로, 처음 몇 프레임은 성긴 단계로 그릴 수 있다. 들 것이 없거나 실패한 것도
    // 참이다. 값을 프레임마다 바꾸는 컴포넌트는 늘 거짓일 수 있으므로 기다리는 쪽이 상한을 둔다.
    bool IsSettled() const noexcept {
        return state == RenderComponentReadinessState::Excluded ||
               state == RenderComponentReadinessState::Unavailable ||
               (state == RenderComponentReadinessState::Drawn && !lodsPending &&
                !overridesPending && !texturesPending);
    }
};

} // namespace rocks
