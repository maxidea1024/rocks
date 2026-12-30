#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectArrayPortOf.h>
#include <Plume/PlumeArrayPortKind.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/PlumeArrayPortValues.h>

// 효과 컴포넌트 User 배열 포트의 게임 쪽 API다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절 — UE UNiagaraDataInterfaceArrayFunctionLibrary). 효과
// 컴포넌트 User 포트 override(UserPortOverride) 위에서 동작한다. 설정은 override가 없으면 사본을
// 만들고 그 값을 바꾼 뒤 도는 인스턴스에 반영한다(시뮬레이션은 이어 가고 스크립트가 쓴 인스턴스
// 수정 사본은 버려진다 — UE BeginSetArrayFromBP). 읽기는 도는 인스턴스의 지금 배열(스크립트 수정
// 사본 포함), 인스턴스가 없으면 override, 그것도 없으면 시스템 기본값이다.
//
// 사용 예:
//   const float weights[] = {1.0f, 0.5f, 0.25f};
//   (void)SetEffectArray<float>(effect, "Weights", Span<const float>(weights));
//   Array<float> current(allocator);
//   (void)GetEffectArray(effect, "Weights", current);
//
// 비용: 원소 하나 설정(SetEffectArrayValue)도 배열 복사 하나·실행 객체 사본 하나다. 반복문에서
// 원소마다 부르면 O(N²)다. 여러 원소는 GetEffectArray → 고침 → SetEffectArray로 한 번에 쓴다.
//
// 오류(모든 함수, 이 차례로 본다):
// - 컴포넌트가 World 밖이면 WrongContext.
// - 설정 함수를 편집기 World에서 부르면 WrongContext(부를 때마다 Warning — 레벨 영속 override를
// undo
//   없이 바꾸지 않는다). 읽기는 된다.
// - 시스템 실행 설정이 없으면(준비 전·다시 로드 대기) InvalidArgument.
// - 선언이 없으면 NotFound, DataPort가 아니거나 포트 class가 T의 class가 아니면 TypeMismatch,
//   스크립트가 쓰지 않는 선언이면 NotFound.
// - 범위 밖 원소(index < 0, 설정은 index ≥ 원소 수이고 sizeToFit 거짓·index == INT32_MAX, 읽기는
//   index ≥ 원소 수)면 InvalidArgument.
// - 할당 실패는 OutOfMemory. 실패면 아무것도 바꾸지 않는다.
//
// 스레드: 효과 컴포넌트 API와 같다(게임 스레드, Plume tick 밖).
namespace rocks {

class EffectComponent;

namespace detail {

// 아래 템플릿의 원소 타입을 지운 본체다(kind의 원소 PlumeArrayPortElementSize byte씩).
ROCKS_ENGINEPLUME_API Result<void> SetEffectArrayBytes(EffectComponent& effect, StringView name,
                                                       PlumeArrayPortKind kind, const void* data,
                                                       usize count) noexcept;
ROCKS_ENGINEPLUME_API Result<void>
SetEffectArrayElementBytes(EffectComponent& effect, StringView name, PlumeArrayPortKind kind,
                           int32 index, const void* value, bool sizeToFit) noexcept;
// 지금 읽기 배열이다(9.13.6절 읽기 차례). 수명: 돌려준 data는 그 인스턴스의 다음 tick·User 포트
// 바꾸기 전까지 유효하다(바로 복사한다).
ROCKS_ENGINEPLUME_API Result<PlumeArrayPortValues>
ReadEffectArrayBytes(const EffectComponent& effect, StringView name,
                     PlumeArrayPortKind kind) noexcept;

} // namespace detail

// name 배열을 values로 바꾼다. T: float·Vec2·Vec3·Vec4·LinearColor·Quat·int32·uint8·bool.
template <typename T>
Result<void> SetEffectArray(EffectComponent& effect, StringView name,
                            Span<const T> values) noexcept {
    using Port = typename EffectArrayPortOf<T>::Port;
    return detail::SetEffectArrayBytes(effect, name, PlumeArrayPortTraits<Port>::Kind,
                                       values.Data(), values.Size());
}

// name 배열의 index 원소를 value로 바꾼다. sizeToFit이면 index + 1까지 원소 기본값(Color 흰색,
// Quat 단위, 그 밖 0)으로 늘린다.
template <typename T>
Result<void> SetEffectArrayValue(EffectComponent& effect, StringView name, int32 index,
                                 const T& value, bool sizeToFit) noexcept {
    using Port = typename EffectArrayPortOf<T>::Port;
    return detail::SetEffectArrayElementBytes(effect, name, PlumeArrayPortTraits<Port>::Kind, index,
                                              &value, sizeToFit);
}

// name 배열을 out에 복사한다(out은 먼저 빈다).
template <typename T>
Result<void> GetEffectArray(const EffectComponent& effect, StringView name,
                            Array<T>& out) noexcept {
    using Port = typename EffectArrayPortOf<T>::Port;
    out.Clear();
    auto values = detail::ReadEffectArrayBytes(effect, name, PlumeArrayPortTraits<Port>::Kind);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    if (auto reserved = out.TryReserve(values.Value().count); !reserved) {
        return reserved;
    }

    const T* data = static_cast<const T*>(values.Value().data);
    for (usize index = 0; index < values.Value().count; ++index) {
        (void)out.TryPushBack(data[index]); // 위에서 자리를 잡았다
    }

    return Result<void>::Success();
}

// name 배열의 index 원소다.
template <typename T>
Result<T> GetEffectArrayValue(const EffectComponent& effect, StringView name,
                              int32 index) noexcept {
    using Port = typename EffectArrayPortOf<T>::Port;
    auto values = detail::ReadEffectArrayBytes(effect, name, PlumeArrayPortTraits<Port>::Kind);
    if (!values) {
        return Result<T>::Failure(values.Error());
    }

    if (index < 0 || static_cast<usize>(index) >= values.Value().count) {
        return Result<T>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<T>::Success(static_cast<const T*>(values.Value().data)[index]);
}

// Position 배열(PositionArrayPort)이다. 세계 위치(cm, double)와 시뮬레이션 float 위치 사이를 도는
// 인스턴스의 LWC tile 원점 O(인스턴스가 없으면 0)로 바꾼다: 설정은 float(world − O), 읽기는
// double(sim) + O. tile이 바뀌면(PlumeSystemBatchSpace) 저장된 값은 옮기지 않으므로 다시 설정한다.
//   const Vec3d points[] = {Vec3d(0.0, 0.0, 100.0)};
//   (void)SetEffectArrayPositions(effect, "Targets", Span<const Vec3d>(points));
ROCKS_ENGINEPLUME_API Result<void> SetEffectArrayPositions(EffectComponent& effect, StringView name,
                                                           Span<const Vec3d> world) noexcept;
ROCKS_ENGINEPLUME_API Result<void> SetEffectArrayPositionValue(EffectComponent& effect,
                                                               StringView name, int32 index,
                                                               const Vec3d& world,
                                                               bool sizeToFit) noexcept;
ROCKS_ENGINEPLUME_API Result<void> GetEffectArrayPositions(const EffectComponent& effect,
                                                           StringView name,
                                                           Array<Vec3d>& world) noexcept;
ROCKS_ENGINEPLUME_API Result<Vec3d>
GetEffectArrayPositionValue(const EffectComponent& effect, StringView name, int32 index) noexcept;

// Matrix 배열(MatrixArrayPort)이다. applyLwcRebase면 세계 ↔ 시뮬레이션 행렬로 바꾼다(UE
// bApplyLWCRebase — 이동 칸 m[12..14]에서 원점 O를 빼고 더한다, 나머지 열두 칸은 그대로). 그 뒤
// float로 바꾼다. 늘린 원소는 단위 행렬이다.
ROCKS_ENGINEPLUME_API Result<void> SetEffectArrayMatrices(EffectComponent& effect, StringView name,
                                                          Span<const Mat4d> values,
                                                          bool applyLwcRebase) noexcept;
ROCKS_ENGINEPLUME_API Result<void> SetEffectArrayMatrixValue(EffectComponent& effect,
                                                             StringView name, int32 index,
                                                             const Mat4d& value, bool sizeToFit,
                                                             bool applyLwcRebase) noexcept;
ROCKS_ENGINEPLUME_API Result<void> GetEffectArrayMatrices(const EffectComponent& effect,
                                                          StringView name, Array<Mat4d>& out,
                                                          bool applyLwcRebase) noexcept;
ROCKS_ENGINEPLUME_API Result<Mat4d> GetEffectArrayMatrixValue(const EffectComponent& effect,
                                                              StringView name, int32 index,
                                                              bool applyLwcRebase) noexcept;

} // namespace rocks
