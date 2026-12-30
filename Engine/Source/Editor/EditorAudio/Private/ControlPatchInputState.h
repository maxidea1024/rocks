#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Curves/TangentCurve.h>

namespace rocks {

class ControlPatch;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 에셋 참조 하나의 상태다.
enum class ControlReferenceState : uint8 {
    // 비었다.
    Unset,
    // 가리키는 에셋을 찾지 못했다.
    Missing,
    Set
};

// 엔진이 입력을 섞지 못하는 까닭이다.
enum class ControlPatchProblem : uint8 {
    None,
    ParameterMissing,
    ParameterOutOfRange,
    CurveMissing,
    ScalarOutOfRange,
    // 곡선의 모든 값이 유한하지 않다(차트가 점을 만든 뒤에 안다).
    NoValue
};

// 곡선 한 축의 매개변수다. 비었으면 엔진처럼 기본 매개변수의 값이다.
struct ControlPatchAxis {
    explicit ControlPatchAxis(Allocator& allocator) noexcept : name(allocator) {
    }

    ControlReferenceState state = ControlReferenceState::Unset;
    String name;
    audio::ControlParameterValues values{};
};

// patch 입력 하나를 그리는 데 쓰는 값이다(Docs/Design/AudioSystem 3.65.4절). Read를 다시 부르면
// 메모리를 다시 쓴다.
//
// 사용 예:
//   ControlPatchInputState state(allocator);
//   if (state.Read(packages, patch, 0)) { chart.Show(state); }
struct ControlPatchInputState {
    explicit ControlPatchInputState(Allocator& allocator) noexcept
        : busName(allocator), input(allocator), output(allocator), custom(allocator),
          externalCurveName(allocator) {
    }

    // patch의 index번째 입력을 읽는다. 찾지 못한 에셋은 state에 적는다. 이름은 에셋 이름이다. 오류:
    // 할당 실패, ReadAssetName의 오류.
    Result<void> Read(EditorPackageSet& packages, const ControlPatch& patch, usize index) noexcept;

    ControlReferenceState bus = ControlReferenceState::Unset;
    String busName;
    // 가로는 버스의 매개변수, 세로는 patch의 출력 매개변수다.
    ControlPatchAxis input;
    ControlPatchAxis output;
    audio::ControlCurveKind kind = audio::ControlCurveKind::Linear;
    float scalar = audio::ControlCurveDefaultScalar;
    // Custom일 때만 뜻이 있다. customFound가 거짓이면 외부 곡선을 찾지 못했다.
    TangentCurve custom;
    bool customFound = true;
    // Custom 곡선이 쓰는 외부 곡선이다. Unset이면 입력 안의 곡선이다.
    ControlReferenceState externalCurve = ControlReferenceState::Unset;
    String externalCurveName;
    bool bypass = false;
};

// 엔진이 state의 입력을 섞지 못하는 까닭이다. 값을 계산하지 않으므로 NoValue는 내지 않는다.
ControlPatchProblem FindControlPatchProblem(const ControlPatchInputState& state) noexcept;

} // namespace rocks::editor
