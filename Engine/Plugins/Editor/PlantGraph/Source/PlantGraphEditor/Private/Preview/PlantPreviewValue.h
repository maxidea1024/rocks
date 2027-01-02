#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// 뼈대의 선을 무엇으로 칠할지다(Docs/Design/Foliage 21.5절).
namespace rocks::plant {

struct PlantPreviewDraft;
struct PlantSkeleton;

enum class PlantPreviewValue : uint8 {
    // 한 가지 색이다.
    None,
    // cm다.
    Radius,
    // 뿌리에서 가지를 따라 잰 길이(cm)다.
    LengthFromRoot,
    // 줄기가 1이다.
    Generation,
    // 눈의 나이(해)다.
    Age,
    // 눈이 받은 빛이다.
    Light,
    // 줄기 끝에서 뿌리로 갈수록 쌓이는 호르몬이다.
    Ethylene
};

inline constexpr uint32 PlantPreviewValueCount = 7;

// 나이, 빛, 호르몬은 성장으로 만든 뼈대에만 있다.
constexpr bool NeedsPlantGrowth(PlantPreviewValue value) noexcept {
    return value == PlantPreviewValue::Age || value == PlantPreviewValue::Light ||
           value == PlantPreviewValue::Ethylene;
}

// draft.branches의 선마다 끝점의 값을 draft.values에 적고 범위를 구한다. 선의 차례는 가지의
// 점 차례와 같아야 한다. 오류: 할당 실패.
Result<void> GatherPlantValues(const PlantSkeleton& skeleton, PlantPreviewDraft& draft) noexcept;

// 0(파랑)에서 1(빨강)까지의 색이다. 범위를 벗어난 값은 가까운 끝이고, 수가 아니면 0이다.
// RenderSimpleColor와 같은 값이다.
uint32 PlantValueColor(float amount) noexcept;

} // namespace rocks::plant
