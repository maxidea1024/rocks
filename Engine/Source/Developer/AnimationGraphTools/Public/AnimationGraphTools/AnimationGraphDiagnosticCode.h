#pragma once

#include <Base/Types.h>

namespace rocks {

// 애니메이션 그래프의 컴파일 진단 코드다(Docs/Design/AnimationGraph 13.11절). 공통 불변식의 번호와
// 겹치지 않게 1000부터 쓴다. 편집기와 자동화가 번호로 알아보므로 끝에만 더한다.
enum class AnimationGraphDiagnosticCode : uint32 {
    None = 0,
    // 문서가 애니메이션 그래프가 아니다.
    WrongDomain = 1000,
    // 접힌 그래프를 펼 수 없다.
    CollapsedInvalid,
    UnknownNodeType,
    NodeVersionMismatch,
    // 이 자리에 둘 수 없는 노드다.
    NodeNotAllowed,
    MissingOutput,
    DuplicateOutput,
    MissingPoseInput,
    // 자세 하나를 두 곳에서 쓴다.
    PoseOutputShared,
    Cycle,
    // 저장한 자세를 거친 순환이다.
    SavedPoseCycle,
    InvalidProperties,
    InvalidPinValue,
    TypeMismatch,
    // 없어진 핀에 간선이 남아 있다.
    RetainedPinConnected,
    UnknownParameter,
    ParameterTypeMismatch,
    InvalidParameter,
    DuplicateParameter,
    TooManyParameters,
    // 에셋을 고르지 않았거나 참조 배열에 없다.
    UnresolvedAsset,
    EmptySavedPoseName,
    DuplicateSavedPose,
    UnknownSavedPose,
    AdditiveMismatch,
    // 경고: 축이 하나인 블렌드에 Y를 이었다.
    BlendAxisUnused,
    ProgramTooLarge,
    // 만든 프로그램을 다시 읽지 못했다. 컴파일러의 결함이다.
    InternalError,
    // 클립이나 블렌드의 스켈레톤이 그래프와 다르다.
    SkeletonMismatch,
    // 슬롯 노드에 슬롯을 고르지 않았다.
    EmptySlotName,
    // 경고: 같은 슬롯을 쓰는 노드가 또 있다.
    DuplicateSlot,
    // 핀을 이을 때만 쓴다: 상태를 자기 자신에게 이었다.
    StateToItself,
    // 핀을 이을 때만 쓴다: 전이나 입구를 다른 전이에 이었다.
    TransitionToTransition
};

} // namespace rocks
