#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Curves/TangentCurve.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class ControlPatch;
class ObjectRegistry;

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
//   if (state.Read(registry, access, patch, 0)) { chart.Show(state); }
struct ControlPatchInputState {
    explicit ControlPatchInputState(Allocator& allocator) noexcept
        : busName(allocator), input(allocator), output(allocator), custom(allocator) {
    }

    // patch의 index번째 입력을 읽는다. 찾지 못한 에셋은 state에 적는다. 오류: 할당 실패.
    Result<void> Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const ControlPatch& patch, usize index) noexcept;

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
    bool bypass = false;
};

} // namespace rocks::editor
