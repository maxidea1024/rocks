#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 읽지 않은 셀 하나를 멀리서 대신 그리는 Actor다(UE AWorldPartitionHLOD — Docs/Design/Hlod 2.5절).
// HLOD 굽기만 만들고 HLOD 레벨에 저장한다. 원본 셀이 올라와 있으면 숨고, 내려가면 보인다. 충돌이
// 없으므로 로드 범위보다 먼 곳의 line trace는 맞지 않는다.
//
// 표시는 HLOD 런타임이 바꾼다. 게임 코드가 SetActorHiddenInGame을 부르면 다음 상태 변화 때 덮인다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, NotPlaceable, DisplayName = "HLOD Actor")
class ROCKS_HLOD_API HlodActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit HlodActor(Allocator& allocator) noexcept;
    ~HlodActor() noexcept override;

    // 선언 root의 기본값을 정한다(Mobility Static — Docs/Design/Prefab 10.2절).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // HLOD 단계다(0부터, 클수록 멀다). 디버그 보기와 통계가 쓴다.
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "HLOD", Help = "HLOD stage of the actor.")
    uint8 stage = 0;

protected:
    // 빌더가 만든 Component가 붙는 root다.
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;
};

} // namespace rocks
