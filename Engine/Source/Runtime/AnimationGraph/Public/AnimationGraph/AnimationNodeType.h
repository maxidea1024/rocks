#pragma once

#include <AnimationGraph/AnimationNodeAssetField.h>
#include <AnimationGraph/AnimationNodePin.h>
#include <AnimationGraph/AnimationPoseFunctions.h>
#include <AnimationGraph/AnimationPoseSpace.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/Traits.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 애니메이션 그래프의 노드 종류 서술이다(Docs/Design/AnimationGraph 13.3절).
namespace rocks::nodegraph {

class NodePropertyReader;

} // namespace rocks::nodegraph

namespace rocks {

class AnimationNodePinList;
class AnimationReferenceSink;
class AnimationSettingsReader;
class AnimationValueContext;

// 노드가 하는 일이다.
enum class AnimationNodeKind : uint8 {
    // 파라미터의 값을 그대로 준다. 계산하지 않는다.
    Parameter,
    // 속성에 적은 값을 그대로 준다. 계산하지 않는다.
    Constant,
    // 입력 값에서 출력 값을 계산한다.
    Value,
    // 자세를 만든다.
    Pose,
    // 자세에 이름을 붙인다.
    SavePose,
    // 이름을 붙인 자세를 읽는다.
    UsePose,
    // 그래프의 결과다. 상태 그래프의 결과도 이것이다.
    Output,
    // 상태를 골라 재생하는 pose 노드다. pose 입력은 문서에 핀으로 보이지 않고 상태마다 하나씩
    // 있다(16.2절).
    StateMachine,
    // 이 그래프를 부른 그래프가 준 자세다. 주 그래프에만 있다(19.2절).
    InputPose,
    // 다른 그래프를 불러 그 결과를 낸다.
    CallGraph,
    // 전이 그래프에서 떠나는 자세와 들어가는 상태의 자세다. 상태 기계가 평가할 때 준다(17.6절).
    TransitionSource,
    TransitionTarget,
    // 아래는 상태 기계 그래프의 구조다. 실행하는 노드가 되지 않는다.
    State,
    // 여러 전이가 거쳐 가는 자리다.
    StateJunction,
    // 여러 상태를 한 노드로 가리킨다.
    StateAlias,
    // 처음 상태를 가리킨다.
    StateEntry,
    StateTransition,
    // 조건 그래프의 결과다.
    ConditionOutput
};

// AnimationNodeType::pose가 있는 종류인지다.
constexpr bool HasAnimationPoseFunctions(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::Pose || kind == AnimationNodeKind::StateMachine;
}

// 노드를 놓을 수 있는 곳이다.
enum class AnimationNodePlacement : uint8 {
    Anywhere,
    // pose 노드의 값 입력을 계산하는 곳에만 둔다.
    PoseInputs,
    // 상태 기계의 전이 조건에만 둔다.
    Conditions,
    // 전이 그래프에서 pose 노드의 값 입력을 계산하는 곳에만 둔다.
    Transitions
};

// 값 노드의 결과를 쓰는 곳이다.
enum class AnimationValueUse : uint8 {
    // 주 그래프와 상태 그래프의 pose 노드다.
    Pose,
    // 전이 그래프의 pose 노드다.
    TransitionPose,
    // 전이나 분기점의 조건이다.
    Condition
};

// placement인 값 노드를 그곳에서 쓸 수 있는지다.
constexpr bool CanUseAnimationValue(AnimationNodePlacement placement,
                                    AnimationValueUse use) noexcept {
    switch (placement) {
    case AnimationNodePlacement::Anywhere:
        return true;
    case AnimationNodePlacement::PoseInputs:
        return use != AnimationValueUse::Condition;
    case AnimationNodePlacement::Conditions:
        return use == AnimationValueUse::Condition;
    case AnimationNodePlacement::Transitions:
        return use == AnimationValueUse::TransitionPose;
    }

    return false;
}

// 속성 struct의 schema를 주는 함수다. 예: &GeneratedType<MyProperties>::Schema
using AnimationPropertiesSchemaFn = const TypeSchema& (*)() noexcept;

// 속성에 따라 달라지는 핀을 pins 뒤에 더한다. 같은 속성에는 늘 같은 핀을 낸다.
using AnimationDescribePinsFn = Result<void> (*)(nodegraph::NodePropertyReader& properties,
                                                 AnimationNodePinList& pins) noexcept;

// 속성을 settings에 읽는다. settings는 settingsSize와 settingsAlign에 맞는 빈 메모리다.
// ReadAnimationSettings로 만든다.
using AnimationReadSettingsFn = Result<void> (*)(AnimationSettingsReader& reader,
                                                 void* settings) noexcept;

// 속성이 가리키는 에셋을 모두 알린다. 고르지 않은 칸도 0으로 알린다.
using AnimationCollectReferencesFn = Result<void> (*)(nodegraph::NodePropertyReader& properties,
                                                      AnimationReferenceSink& references) noexcept;

// 값을 계산한다. inputs와 outputs는 핀의 순서와 같고, outputs는 0으로 채워져 있다. 할당하거나
// 막히는 일을 하지 않는다. 여러 캐릭터를 여러 스레드가 함께 계산하므로 전역 상태를 바꾸지 않는다.
using AnimationValueFn = void (*)(AnimationValueContext& context, const void* settings,
                                  Span<const AnimationValueSlot> inputs,
                                  Span<AnimationValueSlot> outputs) noexcept;

// 노드 종류 하나의 서술이다. 문서의 노드와 실행 함수를 함께 정한다. 도구가 이 내용으로 편집기의
// 노드를 만든다.
//
// 가리키는 글자와 배열은 노드 모듈의 정적 자료여야 한다. 등록할 때 복사하지 않는다.
//
// 사용 예(게임 모듈의 값 노드):
//   void EvaluateSquare(AnimationValueContext&, const void*, Span<const AnimationValueSlot> inputs,
//                       Span<AnimationValueSlot> outputs) noexcept {
//       const float value = inputs[0].AsFloat();
//       outputs[0] = AnimationValueSlot::FromFloat(value * value);
//   }
//
//   constexpr AnimationNodePin SquarePins[] = {
//       AnimationInputPin("Value", AnimationPinType::Float),
//       AnimationOutputPin("Result", AnimationPinType::Float),
//   };
//
//   AnimationNodeType square;
//   square.key = "Game.Square";
//   square.kind = AnimationNodeKind::Value;
//   square.pins = SquarePins;
//   square.evaluate = &EvaluateSquare;
//   square.displayName = "Square";
//   square.category = "Math";
//   auto registered = EngineAnimationNodes().Register(square, moduleLease);
struct AnimationNodeType {
    // 문서와 프로그램에 적는 이름이다. "모듈.이름" 모양을 권한다. 영문자, 숫자, '.', '_'만 쓴다.
    StringView key;
    // 핀, 속성, 계산의 뜻이 바뀌면 올린다. 1보다 크면 migrate가 있어야 한다.
    uint32 version = 1;
    AnimationNodeKind kind = AnimationNodeKind::Value;
    AnimationNodePlacement placement = AnimationNodePlacement::Anywhere;
    Span<const AnimationNodePin> pins;
    // properties가 있어야 쓸 수 있다.
    AnimationDescribePinsFn describePins = nullptr;
    // 없으면 속성이 없는 노드다.
    AnimationPropertiesSchemaFn properties = nullptr;
    // 옛 버전의 노드를 옮긴다. 속성 struct의 버전을 올렸거나 기본값을 바꿨으면 여기서 Record를 지금
    // 버전으로 다시 쓴다. 실행 중에는 지금 버전만 읽는다.
    nodegraph::MigrateFn migrate = nullptr;
    // 0이면 설정이 없고 계산 함수가 nullptr을 받는다.
    uint32 settingsSize = 0;
    uint32 settingsAlign = 1;
    AnimationReadSettingsFn readSettings = nullptr;
    // 엔진이 아는 종류(클립, 블렌드, 커브, 그래프)의 에셋을 알린다.
    AnimationCollectReferencesFn collectReferences = nullptr;
    // 다른 모듈의 에셋을 고르는 칸이다. properties가 있어야 쓸 수 있다. collectReferences에서 따로
    // 알리지 않는다.
    Span<const AnimationNodeAssetField> assetFields;
    // 참이면 평가하기 전에 컴포넌트가 준 값을 모은다(AnimationGraphEvaluation::inputs). Pose에만
    // 쓴다.
    bool usesInputs = false;
    // 참이면 자세의 어느 본이든 다른 본의 결과를 바꾼다(IK, 리타깃). 본 몇 개만 묻는 질의도 모든
    // 본을 계산해 노드에 준다. Pose에만 쓴다.
    bool needsEveryBone = false;
    // 참이면 커브가 자세를 바꾼다(커브로 켜는 발 고정). 자세만 묻는 질의도 커브를 구한다. Pose에만
    // 쓴다.
    bool readsCurves = false;
    // Pose에만 쓴다. 입력으로 받는 자세와 내는 자세의 종류다. Asset이면 collectReferences가
    // 클립이나 블렌드를 하나 이상 알려야 하고, 모두 같은 종류의 자세여야 한다.
    AnimationPoseRule poseRule = AnimationPoseRule::Pose;
    // HasAnimationPoseFunctions인 종류에만 있고, 꼭 있어야 한다. AnimationPoseFunctionsOf로 만든다.
    AnimationPoseFunctions pose;
    // Value가 캐릭터마다 갖는 상태의 크기다(AnimationValueContext::State). 0으로 채워 만들고
    // 소멸자를 부르지 않는다. 0이 아니면 placement가 PoseInputs여야 한다. 조건은 한 갱신에 여러 번
    // 계산하기 때문이다.
    uint32 valueStateSize = 0;
    uint32 valueStateAlign = 1;
    // Value에만 있고, 꼭 있어야 한다.
    AnimationValueFn evaluate = nullptr;
    // 문서의 노드가 갖는 하위 그래프다. 역할은 AnimationGraphRole이다.
    Span<const nodegraph::OwnedGraphRole> ownedGraphs;
    // 영어다.
    StringView displayName;
    StringView category;
    StringView tooltip;
};

// 타입이 있는 읽기 함수를 readSettings에 넣을 수 있게 바꾼다. T는 기본 생성할 수 있고 소멸자가
// 없어야 한다.
//
// 사용 예:
//   type.settingsSize = sizeof(CurveSettings);
//   type.settingsAlign = alignof(CurveSettings);
//   type.readSettings = &ReadAnimationSettings<CurveSettings, &ReadCurveSettings>;
template <typename T, Result<void> (*Read)(AnimationSettingsReader&, T&) noexcept>
Result<void> ReadAnimationSettings(AnimationSettingsReader& reader, void* settings) noexcept {
    static_assert(IsTriviallyDestructibleV<T>, "Animation settings have no destructor");
    return Read(reader, *InitializeAt<T>(settings));
}

} // namespace rocks
