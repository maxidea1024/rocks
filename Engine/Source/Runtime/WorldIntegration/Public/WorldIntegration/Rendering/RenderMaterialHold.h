#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <WorldIntegration/Rendering/RenderMaterialHoldState.h>

namespace rocks {

class RenderSceneSubsystem;

namespace detail {

class RenderMaterialHoldList;

} // namespace detail

// 곧 쓸 머티리얼을 화면에 나오기 전에 올려 두고 쥐는 핸들이다(Docs/Design/MaterialHold). 머티리얼은
// 누가 쓰기 시작해야 읽히므로, 장면이 순간에 바뀌는 컷에서 새 머티리얼로 갈아 끼우면 몇 프레임 늦게
// 나온다. 미리 쥐어 두면 바꾼 프레임에 바로 나온다. RenderSceneSubsystem::HoldMaterial이 만든다.
// 이동만 되고, 사라지거나 Reset하면 놓는다.
//
// - Ready는 머티리얼, 셰이더, 텍스처의 모든 mip이 올라와 있고 렌더러가 받았다는 뜻이다.
//   파이프라인은 약속하지 않으므로 처음 그리는 프레임이 길어질 수 있다. 가상 텍스처의 페이지와
//   sparse volume texture의 큰 mip은 화면이 읽어야 올라온다.
// - 쥔 동안 텍스처의 모든 mip이 메모리에 남는다. 필요한 구간 바로 앞에서 쥐고 끝나면 놓는다.
// - Loading이 끝난다는 보장은 없다. 기다리는 쪽이 시간의 상한을 둔다.
// - 새 모습이 나온 뒤에 놓는다. 숨긴 컴포넌트나 메시를 읽는 중인 컴포넌트는 아직 머티리얼을 쓰지
//   않으므로, 먼저 놓으면 내려갔다가 다시 올라온다.
// - 지형, 지형의 풀, UI와, 런타임 머티리얼로 render target에 그리기에는 통하지 않는다.
//
// 사용 예(컷에서 구름을 바꾼다):
//   auto held = scene->HoldMaterial(valleyClouds);        // 컷 몇 초 전
//   if (!held) { return held.Error(); }
//   valleyCloudsHold_ = Move(held.Value());
//   ...
//   if (!valleyCloudsHold_.IsSettled() && waited < MaxCutDelay) { return; } // 컷을 미룬다(선택)
//   clouds.SetMaterial(valleyCloudsAsset);                // 이 프레임에 바로 새 구름이다
//   ...
//   valleyCloudsHold_.Reset();                            // 새 구름이 나온 뒤
//
// 스레드: 게임 스레드에서만 쓰고 놓는다.
// 수명: World보다 오래 살아도 된다(그때는 Empty다). World에 넘긴 allocator보다는 먼저 사라져야
// 한다. 핸들이 가리키는 목록의 메모리를 그 allocator에 돌려주기 때문이다.
class ROCKS_WORLDINTEGRATION_API RenderMaterialHold {
public:
    RenderMaterialHold() noexcept = default;
    ~RenderMaterialHold();
    RenderMaterialHold(RenderMaterialHold&& other) noexcept;
    RenderMaterialHold& operator=(RenderMaterialHold&& other) noexcept;
    RenderMaterialHold(const RenderMaterialHold&) = delete;
    RenderMaterialHold& operator=(const RenderMaterialHold&) = delete;

    // 쥐고 있고 World가 살아 있는지다.
    bool IsValid() const noexcept;
    // 마지막으로 만든 프레임의 상태다. 굳지 않는다: 실패한 에셋을 고쳐 저장하면 Loading을 거쳐
    // Ready가 된다.
    RenderMaterialHoldState State() const noexcept;
    // 더 기다릴 것이 없는지다(Loading이 아니다).
    bool IsSettled() const noexcept;
    // Failed의 까닭이다(그래픽 장치를 잃었으면 Destroyed). Ready인데 읽지 못한 텍스처나 mip이
    // 있으면 DependencyFailed다. 그 밖에는 None이다.
    ErrorCode Error() const noexcept;
    // 지금 놓는다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class RenderSceneSubsystem;

    WeakPtr<detail::RenderMaterialHoldList> list_;
    SlotHandle slot_;
};

} // namespace rocks
