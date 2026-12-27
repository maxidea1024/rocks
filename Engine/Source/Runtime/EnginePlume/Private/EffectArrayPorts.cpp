#include <EnginePlume/EffectArrayPorts.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Plume/BoolArrayPort.generated.h>
#include <Plume/ColorArrayPort.generated.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/IdArrayPort.generated.h>
#include <Plume/Int32ArrayPort.generated.h>
#include <Plume/MatrixArrayPort.generated.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PositionArrayPort.generated.h>
#include <Plume/QuatArrayPort.generated.h>
#include <Plume/UInt8ArrayPort.generated.h>
#include <Plume/Vector2ArrayPort.generated.h>
#include <Plume/Vector4ArrayPort.generated.h>
#include <Plume/VectorArrayPort.generated.h>
#include <World/World.h>

#include "EffectArrayPortAccess.h"

// 배열 포트 게임 API다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.6절 — UE
// UNiagaraDataInterfaceArrayFunctionLibrary). 설정은 검사 → 새 배열(할당은 모두 여기서) → 효과
// 컴포넌트 한 길(ReplaceUserPortValues)이다.
namespace rocks {

namespace {

using Access = detail::EffectArrayPortAccess;

template <class Port>
using ElementOf = typename PlumeArrayPortTraits<Port>::Element;

template <class P>
struct PortTag {
    using Port = P;
};

// 객체 values와 context의 새 배열을 맞바꾼다(할당 없음 — 다시 부르면 되돌린다).
template <class Port>
Result<void> SwapPortValues(World& world, ObjectHandle object, void* context) noexcept {
    Array<ElementOf<Port>>& values = *static_cast<Array<ElementOf<Port>>*>(context);
    return world.With<Port>(object, [&](Port& port) noexcept {
        Array<ElementOf<Port>> previous = Move(port.values);
        port.values = Move(values);
        values = Move(previous);
    });
}

Allocator& ValuesAllocator(EffectComponent& effect) noexcept {
    return effect.GetWorld().Objects().ObjectAllocator();
}

// 배열 전체를 convert(source 원소)로 바꾼다.
template <class Port, class Source, class Convert>
Result<void> SetArray(EffectComponent& effect, StringView name, Span<const Source> input,
                      Convert convert) noexcept {
    auto declared = Access::Find(effect, name, TypeIdOf<Port>(), true);
    if (!declared) {
        return Result<void>::Failure(declared.Error());
    }

    Array<ElementOf<Port>> values(ValuesAllocator(effect));
    if (auto reserved = values.TryReserve(input.Size()); !reserved) {
        return reserved;
    }

    for (const Source& item : input) {
        (void)values.TryPushBack(convert(item)); // 위에서 자리를 잡았다
    }

    return Access::Replace(effect, *declared.Value(), TypeIdOf<Port>(), &SwapPortValues<Port>,
                           &values);
}

// index 원소를 value로 바꾼다(sizeToFit이면 원소 기본값으로 늘린다 — UE AddDefaulted는 Quat·
// Matrix·Color를 초기화하지 않는다).
template <class Port>
Result<void> SetArrayElement(EffectComponent& effect, StringView name, int32 index,
                             const ElementOf<Port>& value, bool sizeToFit) noexcept {
    using Element = ElementOf<Port>;
    auto declared = Access::Find(effect, name, TypeIdOf<Port>(), true);
    if (!declared) {
        return Result<void>::Failure(declared.Error());
    }

    auto view = Access::View(effect, *declared.Value(), TypeIdOf<Port>());
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    auto current = PlumeReadArrayPort<Port>(view.Value());
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    const usize count = current.Value().Size();
    if (index < 0 || index == NumericLimits<int32>::Max() ||
        (static_cast<usize>(index) >= count && !sizeToFit)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize at = static_cast<usize>(index);
    const usize size = at < count ? count : at + 1;
    Array<Element> values(ValuesAllocator(effect));
    if (auto reserved = values.TryReserve(size); !reserved) {
        return reserved;
    }

    for (const Element& item : current.Value()) {
        (void)values.TryPushBack(item); // 위에서 자리를 잡았다
    }

    const Element& fill = *static_cast<const Element*>(
        PlumeArrayPortDefaultElement(PlumeArrayPortTraits<Port>::Kind));
    while (values.Size() < size) {
        (void)values.TryPushBack(fill); // 위에서 자리를 잡았다
    }

    values[at] = value;
    return Access::Replace(effect, *declared.Value(), TypeIdOf<Port>(), &SwapPortValues<Port>,
                           &values);
}

template <class Port>
Result<Span<const ElementOf<Port>>> ReadArray(const EffectComponent& effect,
                                              StringView name) noexcept {
    using SpanResult = Result<Span<const ElementOf<Port>>>;
    auto declared = Access::Find(effect, name, TypeIdOf<Port>(), false);
    if (!declared) {
        return SpanResult::Failure(declared.Error());
    }

    auto view = Access::View(effect, *declared.Value(), TypeIdOf<Port>());
    if (!view) {
        return SpanResult::Failure(view.Error());
    }

    return PlumeReadArrayPort<Port>(view.Value());
}

// kind의 포트 class로 function(PortTag<Port>)을 부른다. 범위 밖 kind는 InvalidArgument다.
template <class Returned, class Function>
Returned WithPortKind(PlumeArrayPortKind kind, Function&& function) noexcept {
    switch (kind) {
    case PlumeArrayPortKind::Float:
        return function(PortTag<FloatArrayPort>{});
    case PlumeArrayPortKind::Vector2:
        return function(PortTag<Vector2ArrayPort>{});
    case PlumeArrayPortKind::Vector:
        return function(PortTag<VectorArrayPort>{});
    case PlumeArrayPortKind::Position:
        return function(PortTag<PositionArrayPort>{});
    case PlumeArrayPortKind::Vector4:
        return function(PortTag<Vector4ArrayPort>{});
    case PlumeArrayPortKind::Color:
        return function(PortTag<ColorArrayPort>{});
    case PlumeArrayPortKind::Quat:
        return function(PortTag<QuatArrayPort>{});
    case PlumeArrayPortKind::Matrix:
        return function(PortTag<MatrixArrayPort>{});
    case PlumeArrayPortKind::Int32:
        return function(PortTag<Int32ArrayPort>{});
    case PlumeArrayPortKind::UInt8:
        return function(PortTag<UInt8ArrayPort>{});
    case PlumeArrayPortKind::Bool:
        return function(PortTag<BoolArrayPort>{});
    case PlumeArrayPortKind::Id:
        return function(PortTag<IdArrayPort>{});
    }

    return Returned::Failure(ErrorCode::InvalidArgument);
}

// 시뮬레이션 공간 원점이다(도는 인스턴스의 LWC tile × tile 크기, 인스턴스가 없으면 0 — UE
// GetLWCConverter).
Vec3d SimulationOrigin(const EffectComponent& effect) noexcept {
    const PlumeSystemInstance* instance = Access::Instance(effect);
    if (instance == nullptr) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    const Vec3 tile = instance->LwcTile();
    const double size = static_cast<double>(PlumeLwcTileSize);
    return Vec3d(static_cast<double>(tile.x) * size, static_cast<double>(tile.y) * size,
                 static_cast<double>(tile.z) * size);
}

Vec3 ToSimulation(const Vec3d& world, const Vec3d& origin) noexcept {
    return Vec3(static_cast<float>(world.x - origin.x), static_cast<float>(world.y - origin.y),
                static_cast<float>(world.z - origin.z));
}

Vec3d ToWorld(const Vec3& simulation, const Vec3d& origin) noexcept {
    return Vec3d(static_cast<double>(simulation.x) + origin.x,
                 static_cast<double>(simulation.y) + origin.y,
                 static_cast<double>(simulation.z) + origin.z);
}

// 행 우선 행렬의 이동 칸(m[12..14])이다(UE ConcatTranslation — M[3][0..2]).
constexpr usize MatrixTranslation = 12;
constexpr usize MatrixValues = 16;

Mat4 ToSimulationMatrix(const Mat4d& value, const Vec3d& origin, bool rebase) noexcept {
    Mat4 out;
    const double shift[3] = {origin.x, origin.y, origin.z};
    for (usize index = 0; index < MatrixValues; ++index) {
        double component = value.m[index];
        if (rebase && index >= MatrixTranslation && index < MatrixTranslation + 3) {
            component -= shift[index - MatrixTranslation];
        }

        out.m[index] = static_cast<float>(component);
    }

    return out;
}

Mat4d ToWorldMatrix(const Mat4& value, const Vec3d& origin, bool rebase) noexcept {
    Mat4d out;
    const double shift[3] = {origin.x, origin.y, origin.z};
    for (usize index = 0; index < MatrixValues; ++index) {
        double component = static_cast<double>(value.m[index]);
        if (rebase && index >= MatrixTranslation && index < MatrixTranslation + 3) {
            component += shift[index - MatrixTranslation];
        }

        out.m[index] = component;
    }

    return out;
}

// 읽은 배열을 convert로 바꿔 out에 복사한다(out은 먼저 빈다).
template <class Port, class Target, class Convert>
Result<void> CopyArray(const EffectComponent& effect, StringView name, Array<Target>& out,
                       Convert convert) noexcept {
    out.Clear();
    auto values = ReadArray<Port>(effect, name);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    if (auto reserved = out.TryReserve(values.Value().Size()); !reserved) {
        return reserved;
    }

    for (const ElementOf<Port>& item : values.Value()) {
        (void)out.TryPushBack(convert(item)); // 위에서 자리를 잡았다
    }

    return Result<void>::Success();
}

template <class Port, class Target, class Convert>
Result<Target> ArrayValue(const EffectComponent& effect, StringView name, int32 index,
                          Convert convert) noexcept {
    auto values = ReadArray<Port>(effect, name);
    if (!values) {
        return Result<Target>::Failure(values.Error());
    }

    if (index < 0 || static_cast<usize>(index) >= values.Value().Size()) {
        return Result<Target>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Target>::Success(convert(values.Value()[static_cast<usize>(index)]));
}

} // namespace

namespace detail {

Result<void> SetEffectArrayBytes(EffectComponent& effect, StringView name, PlumeArrayPortKind kind,
                                 const void* data, usize count) noexcept {
    return WithPortKind<Result<void>>(kind, [&](auto tag) noexcept {
        using Port = typename decltype(tag)::Port;
        using Element = ElementOf<Port>;
        const Span<const Element> input(static_cast<const Element*>(data), count);
        return SetArray<Port>(effect, name, input,
                              [](const Element& item) noexcept { return item; });
    });
}

Result<void> SetEffectArrayElementBytes(EffectComponent& effect, StringView name,
                                        PlumeArrayPortKind kind, int32 index, const void* value,
                                        bool sizeToFit) noexcept {
    return WithPortKind<Result<void>>(kind, [&](auto tag) noexcept {
        using Port = typename decltype(tag)::Port;
        return SetArrayElement<Port>(effect, name, index,
                                     *static_cast<const ElementOf<Port>*>(value), sizeToFit);
    });
}

Result<PlumeArrayPortValues> ReadEffectArrayBytes(const EffectComponent& effect, StringView name,
                                                  PlumeArrayPortKind kind) noexcept {
    using ValuesResult = Result<PlumeArrayPortValues>;
    return WithPortKind<ValuesResult>(kind, [&](auto tag) noexcept {
        using Port = typename decltype(tag)::Port;
        auto values = ReadArray<Port>(effect, name);
        if (!values) {
            return ValuesResult::Failure(values.Error());
        }

        return ValuesResult::Success(
            PlumeArrayPortValues{values.Value().Data(), values.Value().Size()});
    });
}

} // namespace detail

Result<void> SetEffectArrayPositions(EffectComponent& effect, StringView name,
                                     Span<const Vec3d> world) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return SetArray<PositionArrayPort>(effect, name, world, [&](const Vec3d& point) noexcept {
        return ToSimulation(point, origin);
    });
}

Result<void> SetEffectArrayPositionValue(EffectComponent& effect, StringView name, int32 index,
                                         const Vec3d& world, bool sizeToFit) noexcept {
    return SetArrayElement<PositionArrayPort>(
        effect, name, index, ToSimulation(world, SimulationOrigin(effect)), sizeToFit);
}

Result<void> GetEffectArrayPositions(const EffectComponent& effect, StringView name,
                                     Array<Vec3d>& world) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return CopyArray<PositionArrayPort>(
        effect, name, world, [&](const Vec3& point) noexcept { return ToWorld(point, origin); });
}

Result<Vec3d> GetEffectArrayPositionValue(const EffectComponent& effect, StringView name,
                                          int32 index) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return ArrayValue<PositionArrayPort, Vec3d>(
        effect, name, index, [&](const Vec3& point) noexcept { return ToWorld(point, origin); });
}

Result<void> SetEffectArrayMatrices(EffectComponent& effect, StringView name,
                                    Span<const Mat4d> values, bool applyLwcRebase) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return SetArray<MatrixArrayPort>(effect, name, values, [&](const Mat4d& value) noexcept {
        return ToSimulationMatrix(value, origin, applyLwcRebase);
    });
}

Result<void> SetEffectArrayMatrixValue(EffectComponent& effect, StringView name, int32 index,
                                       const Mat4d& value, bool sizeToFit,
                                       bool applyLwcRebase) noexcept {
    return SetArrayElement<MatrixArrayPort>(
        effect, name, index, ToSimulationMatrix(value, SimulationOrigin(effect), applyLwcRebase),
        sizeToFit);
}

Result<void> GetEffectArrayMatrices(const EffectComponent& effect, StringView name,
                                    Array<Mat4d>& out, bool applyLwcRebase) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return CopyArray<MatrixArrayPort>(effect, name, out, [&](const Mat4& value) noexcept {
        return ToWorldMatrix(value, origin, applyLwcRebase);
    });
}

Result<Mat4d> GetEffectArrayMatrixValue(const EffectComponent& effect, StringView name, int32 index,
                                        bool applyLwcRebase) noexcept {
    const Vec3d origin = SimulationOrigin(effect);
    return ArrayValue<MatrixArrayPort, Mat4d>(effect, name, index, [&](const Mat4& value) noexcept {
        return ToWorldMatrix(value, origin, applyLwcRebase);
    });
}

} // namespace rocks
