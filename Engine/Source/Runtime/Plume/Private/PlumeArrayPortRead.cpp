#include "PlumeArrayPortRuntime.h"

#include <Core/Result.h>
#include <Plume/BoolArrayPort.generated.h>
#include <Plume/ColorArrayPort.generated.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/IdArrayPort.generated.h>
#include <Plume/Int32ArrayPort.generated.h>
#include <Plume/MatrixArrayPort.generated.h>
#include <Plume/PositionArrayPort.generated.h>
#include <Plume/QuatArrayPort.generated.h>
#include <Plume/UInt8ArrayPort.generated.h>
#include <Plume/VectorArrayPort.generated.h>
#include <Plume/Vector2ArrayPort.generated.h>
#include <Plume/Vector4ArrayPort.generated.h>
#include <Plume/PlumeArrayPortTraits.h>

// 원소 타입을 지운 배열 포트 읽기다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.6절).
namespace rocks {

namespace {

struct ArrayPortKindInfo {
    TypeId type;
    usize elementSize;
    const void* defaultElement;
};

// 원소 기본값이다(9.13.1절 — Color 흰색, Quat·Matrix 단위, Id (-1, -1)).
template <class Port>
constexpr typename PlumeArrayPortTraits<Port>::Element DefaultElement =
    detail::PlumeArrayElement<typename PlumeArrayPortTraits<Port>::Element>::Default();

template <class Port>
ArrayPortKindInfo InfoOf() noexcept {
    return ArrayPortKindInfo{.type = TypeIdOf<Port>(),
                             .elementSize = sizeof(typename PlumeArrayPortTraits<Port>::Element),
                             .defaultElement = &DefaultElement<Port>};
}

// PlumeArrayPortKind 차례다.
const ArrayPortKindInfo& KindInfo(PlumeArrayPortKind kind) noexcept {
    static const ArrayPortKindInfo Kinds[PlumeArrayPortKindCount] = {
        InfoOf<FloatArrayPort>(),    InfoOf<Vector2ArrayPort>(), InfoOf<VectorArrayPort>(),
        InfoOf<PositionArrayPort>(), InfoOf<Vector4ArrayPort>(), InfoOf<ColorArrayPort>(),
        InfoOf<QuatArrayPort>(),     InfoOf<MatrixArrayPort>(),  InfoOf<Int32ArrayPort>(),
        InfoOf<UInt8ArrayPort>(),    InfoOf<BoolArrayPort>(),    InfoOf<IdArrayPort>(),
    };
    return Kinds[static_cast<usize>(kind)];
}

} // namespace

TypeId PlumeArrayPortType(PlumeArrayPortKind kind) noexcept {
    return KindInfo(kind).type;
}

usize PlumeArrayPortElementSize(PlumeArrayPortKind kind) noexcept {
    return KindInfo(kind).elementSize;
}

const void* PlumeArrayPortDefaultElement(PlumeArrayPortKind kind) noexcept {
    return KindInfo(kind).defaultElement;
}

Result<PlumeArrayPortValues> PlumeReadArrayPortValues(const PlumeUserPortView& view,
                                                      PlumeArrayPortKind kind) noexcept {
    if (view.runtime == nullptr || view.objectType != KindInfo(kind).type) {
        return Result<PlumeArrayPortValues>::Failure(ErrorCode::TypeMismatch);
    }

    // objectType이 배열 class이면 그 실행 객체는 그 class의 MakeRuntime이 만든 배열 실행 객체다.
    const auto* runtime = static_cast<const detail::PlumeArrayPortRuntimeBase*>(view.runtime);
    return Result<PlumeArrayPortValues>::Success(runtime->Values(view.data));
}

} // namespace rocks
