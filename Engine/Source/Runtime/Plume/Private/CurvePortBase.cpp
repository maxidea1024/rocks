#include "PlumeAllocator.h"
#include "PlumeCurvePortRuntime.h"

#include <Core/Move.h>
#include <Curves/TangentCurve.h>
#include <Platform/Memory.h>
#include <Plume/CurvePortBase.h>
#include <Plume/PlumeCurveLutBake.h>

// 커브 포트 공통 기반이다.
// 설계: Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2·9.11.6절.
namespace rocks {

namespace {

uint32 CurvePortFloatBits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

bool SameFloat(float left, float right) noexcept {
    return CurvePortFloatBits(left) == CurvePortFloatBits(right);
}

bool SameKey(const TangentCurveKey& left, const TangentCurveKey& right) noexcept {
    return SameFloat(left.time, right.time) && SameFloat(left.value, right.value) &&
           left.interp == right.interp && left.tangentMode == right.tangentMode &&
           left.tangentWeight == right.tangentWeight &&
           SameFloat(left.arriveTangent, right.arriveTangent) &&
           SameFloat(left.arriveTangentWeight, right.arriveTangentWeight) &&
           SameFloat(left.leaveTangent, right.leaveTangent) &&
           SameFloat(left.leaveTangentWeight, right.leaveTangentWeight);
}

// 기본값 유무·값, 앞·뒤 외삽, 키 아홉 칸을 비트로 비교한다(9.11.6절 같음 칸 집합).
bool SameCurve(const TangentCurve& left, const TangentCurve& right) noexcept {
    if (left.defaultValue.HasValue() != right.defaultValue.HasValue() ||
        (left.defaultValue.HasValue() && !SameFloat(*left.defaultValue, *right.defaultValue)) ||
        left.preExtrapolation != right.preExtrapolation ||
        left.postExtrapolation != right.postExtrapolation || left.KeyCount() != right.KeyCount()) {
        return false;
    }

    const Span<const TangentCurveKey> leftKeys = left.Keys();
    const Span<const TangentCurveKey> rightKeys = right.Keys();
    for (usize index = 0; index < leftKeys.Size(); ++index) {
        if (!SameKey(leftKeys[index], rightKeys[index])) {
            return false;
        }
    }

    return true;
}

StringView EffectiveExposedName(const CurvePortBase& port) noexcept {
    return port.exposedName.IsEmpty() ? port.DefaultExposedName() : port.exposedName.View();
}

// lut 값을 to로 복사한다(to의 값 배열 allocator 그대로). 실패하면 to는 그대로다.
Result<void> AssignLut(const PlumeCurveLut& from, PlumeCurveLut& to) noexcept {
    Array<float> values(to.values.GetAllocator());
    if (auto appended = values.TryAppend(from.values.View()); !appended) {
        return appended;
    }

    to.values = Move(values);
    to.minTime = from.minTime;
    to.maxTime = from.maxTime;
    to.invTimeRange = from.invTimeRange;
    to.samplesMinusOne = from.samplesMinusOne;
    to.sourceHash = from.sourceHash;
    return Result<void>::Success();
}

} // namespace

CurvePortBase::CurvePortBase(Allocator& allocator) noexcept
    : PlumeDataPort(allocator), exposedName(allocator), lut(allocator) {
}

PlumeCurveLutSettings CurvePortBase::LutSettings() const noexcept {
    return PlumeCurveLutSettings{.useLut = useLut,
                                 .optimize = optimizeLut,
                                 .threshold = overrideOptimizeThreshold
                                                  ? optimizeThreshold
                                                  : PlumeCurveLutDefaultOptimizeThreshold};
}

Result<void> CurvePortBase::RebuildLut() noexcept {
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = Curves(curves);
    auto baked = PlumeBakeCurveLut(Span<const TangentCurve* const>(curves, count), LutSettings());
    if (!baked) {
        return Result<void>::Failure(baked.Error());
    }

    return AssignLut(baked.Value(), lut);
}

bool CurvePortBase::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const CurvePortBase&>(other);
    if (port.useLut != useLut || port.optimizeLut != optimizeLut ||
        port.overrideOptimizeThreshold != overrideOptimizeThreshold ||
        !SameFloat(port.optimizeThreshold, optimizeThreshold) || port.exposeCurve != exposeCurve ||
        EffectiveExposedName(port) != EffectiveExposedName(*this)) {
        return false;
    }

    const TangentCurve* mine[PlumeCurveMaxComponents] = {};
    const TangentCurve* theirs[PlumeCurveMaxComponents] = {};
    const uint32 count = Curves(mine);
    if (port.Curves(theirs) != count) {
        return false;
    }

    for (uint32 component = 0; component < count; ++component) {
        if (!SameCurve(*mine[component], *theirs[component])) {
            return false;
        }
    }

    return true;
}

Result<void> CurvePortBase::CopyToInternal(const PlumePortCopyTarget& target,
                                           PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<CurvePortBase&>(destination);
    if (auto assigned = port.exposedName.TryAssign(exposedName.View()); !assigned) {
        return assigned;
    }

    const TangentCurve* from[PlumeCurveMaxComponents] = {};
    TangentCurve* to[PlumeCurveMaxComponents] = {};
    const uint32 count = Curves(from);
    if (port.MutableCurves(to) != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 component = 0; component < count; ++component) {
        if (auto copied = to[component]->TryCopyFrom(*from[component]); !copied) {
            return copied;
        }
    }

    port.useLut = useLut;
    port.optimizeLut = optimizeLut;
    port.overrideOptimizeThreshold = overrideOptimizeThreshold;
    port.optimizeThreshold = optimizeThreshold;
    port.exposeCurve = exposeCurve;
    // UE CopyToInternal이 에디터에서 UpdateLUT를 부르는 것과 같다(사본만 굽는다 — PUD275).
    return port.RebuildLut();
}

Result<UniquePtr<PlumePortRuntime>>
CurvePortBase::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = Curves(curves);
    const Span<const TangentCurve* const> curveSpan(curves, count);
    const PlumeCurveLutSettings settings = LutSettings();
    auto hash = PlumeCurveLutSourceHash(curveSpan, settings);
    if (!hash) {
        return RuntimeResult::Failure(hash.Error());
    }

    PlumeCurveLut runtimeLut(detail::PlumeAllocator());
    if (PlumeCurveLutUsable(lut, count, hash.Value())) {
        // 쿠킹 사본처럼 지금 입력으로 구운 LUT다(굽지 않는다).
        if (auto assigned = AssignLut(lut, runtimeLut); !assigned) {
            return RuntimeResult::Failure(assigned.Error());
        }
    } else {
        // 굽지 않았거나 키·설정이 바뀐 객체다(holder 밖 객체·런타임 객체 — 9.11.6절).
        auto baked = PlumeBakeCurveLut(curveSpan, settings);
        if (!baked) {
            return RuntimeResult::Failure(baked.Error());
        }

        runtimeLut = Move(baked.Value());
    }

    // 키 길(useLut 거짓)만 커브 사본을 가진다(9.11.5절).
    Array<TangentCurve> copies(detail::PlumeAllocator());
    if (!useLut) {
        if (auto reserved = copies.TryReserve(count); !reserved) {
            return RuntimeResult::Failure(reserved.Error());
        }

        for (uint32 component = 0; component < count; ++component) {
            TangentCurve copy(detail::PlumeAllocator());
            if (auto copied = copy.TryCopyFrom(*curves[component]); !copied) {
                return RuntimeResult::Failure(copied.Error());
            }

            if (auto pushed = copies.TryPushBack(Move(copy)); !pushed) {
                return RuntimeResult::Failure(pushed.Error());
            }
        }
    }

    auto made =
        UniquePtr<PlumeCurvePortRuntime>::TryMake(detail::PlumeAllocator(), SampleFunctionName(),
                                                  count, useLut, Move(runtimeLut), Move(copies));
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
