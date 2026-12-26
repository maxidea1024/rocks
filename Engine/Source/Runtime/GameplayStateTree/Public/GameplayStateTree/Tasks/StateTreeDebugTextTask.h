#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTask.h>

namespace rocks {

// 상태에 있는 동안 World에 디버그 글자를 띄우는 task다(UE FStateTreeDebugTextTask —
// Docs/Design/StateTree 12.12절). 늘 Running이고 상태의 완료에 들지 않는다. Release 게임에는
// 글자가 나오지 않는다.
//
// 나갈 때 같은 기준 Actor의 디버그 글자를 모두 지운다(UE). 한 Actor에 다른 곳에서 띄운 글자도 함께
// 지워진다.
//
// 사용 예: AI가 어느 상태인지 머리 위에 띄운다. "Attack" 상태에 이 task를 놓고 text = "Attack",
// offset = (0, 0, 100)으로 두고 referenceActor를 문맥 data "Actor"에 묶는다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeDebugTextTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeDebugTextTask(Allocator& allocator) noexcept;

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 띄울 글이다. 비면 instance.bindableText만 띄운다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") String text;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Color textColor = Color::White();
    // 글자 크기 배율이다. 0이면 보이지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0) float fontScale = 1.0f;
    // 기준 Actor에서 잰 거리(cm)다. 기준 Actor가 없으면 월드 자리다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Vec3d offset;
    // 묶지 않은 매개변수의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeDebugTextTaskInstanceData instance;
};

} // namespace rocks
