#pragma once

#include "RigNodeProbe.h"

#include <Platform/PlatformMath.h>
#include <stdio.h>

// 노드의 표 시험이 함께 쓰는 것이다(Docs/Design/ControlRig 10.11절).
namespace rocks::rig_test {

inline constexpr double Huge = 1.0e308;
inline constexpr double Pi = math::Pi<double>;
inline constexpr double NotNumber = platform::PlatformMath::QuietNaN<double>();

struct Numbers {
    static constexpr uint32 MaxCount = 40;

    template <typename... Values>
    constexpr Numbers(Values... numbers) noexcept
        : values{static_cast<double>(numbers)...}, count(sizeof...(numbers)) {
    }

    double values[MaxCount];
    uint32 count;
};

// 입력 핀의 값을 핀의 차례로 이어 적는다. 모자란 핀은 기본값이다. 배열은 원소의 수를 먼저 적는다.
// expected는 출력 핀의 값을 이어 적은 것이다.
struct NodeCase {
    static constexpr uint32 NoError = RigNodeErrorCount;

    constexpr NodeCase(StringView nodeKey, RigValueType any, Numbers inputs, Numbers outputs,
                       uint32 failure = NoError) noexcept
        : key(nodeKey), type(any), given(inputs), expected(outputs), error(failure) {
    }

    constexpr NodeCase(StringView nodeKey, RigValueType any, Numbers inputs, Numbers outputs,
                       RigNodeError failure) noexcept
        : NodeCase(nodeKey, any, inputs, outputs, static_cast<uint32>(failure)) {
    }

    StringView key;
    RigValueType type;
    Numbers given;
    Numbers expected;
    uint32 error;
};

inline constexpr auto Invalid = RigNodeError::InvalidValue;
inline constexpr auto NotFinite = RigNodeError::NotFinite;
inline constexpr int32 Lowest = -2147483647 - 1;
inline constexpr int32 Highest = 2147483647;

// 표의 수를 입력 핀에 나눠 넣는다.
inline void GiveInputs(RigNodeProbe& probe, const Numbers& given) noexcept {
    uint32 next = 0;
    for (uint32 pin = 0; pin < probe.inputs.Size() && next < given.count; ++pin) {
        const RigValueSlot slot = probe.Input(pin);
        if (!slot.IsArray()) {
            next += probe.WriteValue(slot.Type(), given.values + next, slot.Data());
            continue;
        }

        const uint32 count = static_cast<uint32>(given.values[next++]);
        CHECK(slot.Resize(count));
        for (uint32 item = 0; item < count; ++item) {
            next += probe.WriteValue(slot.Type(), given.values + next, slot.Item(item));
        }
    }

    CHECK(next == given.count);
}

// 출력 핀의 값을 모두 이어 적는다. 배열은 원소의 수를 먼저 적는다. 적은 수의 개수를 돌려준다.
inline uint32 TakeOutputs(RigNodeProbe& probe, double* found, double* tolerances) noexcept {
    uint32 count = 0;
    for (uint32 pin = 0; pin < probe.outputs.Size(); ++pin) {
        const RigValueSlot output = probe.Output(pin);
        const uint32 first = count;
        if (!output.IsArray()) {
            count += RigNodeProbe::ReadValue(output.Type(), output.Data(), found + count);
        } else {
            const uint32 items = static_cast<uint32>(output.AsArray().Count());
            found[count++] = items;
            for (uint32 item = 0; item < items; ++item) {
                const bool hasRoom = count + RigPinDefault::MaxNumbers <= Numbers::MaxCount;
                CHECK(hasRoom);
                if (!hasRoom) {
                    return count;
                }

                count += RigNodeProbe::ReadValue(output.Type(), output.AsArray().At(item),
                                                 found + count);
            }
        }

        for (uint32 number = first; number < count; ++number) {
            tolerances[number] = output.Type() == RigValueType::Color ? 1.0e-6 : 1.0e-12;
        }
    }

    return count;
}

// 노드를 한 번 돌려 결과와 오류를 견준다.
inline void CheckCase(const NodeCase& each, uint32 index) noexcept {
    RigNodeProbe probe(each.key, each.type);
    GiveInputs(probe, each.given);
    const RigExecuteResult result = probe.Run();
    bool isRight = result.isComplete &&
                   (each.error == NodeCase::NoError
                        ? result.failureCount == 0
                        : result.failureCount != 0 &&
                              static_cast<uint32>(result.firstFailure.error) == each.error);
    double found[Numbers::MaxCount] = {};
    double tolerances[Numbers::MaxCount] = {};
    const uint32 count = TakeOutputs(probe, found, tolerances);
    isRight = isRight && count == each.expected.count;
    for (uint32 number = 0; isRight && number < count; ++number) {
        const double expected = each.expected.values[number];
        isRight = math::Abs(found[number] - expected) <=
                  tolerances[number] * math::Max(1.0, math::Abs(expected));
    }

    CHECK(isRight);
    if (!isRight) {
        fprintf(stderr, "  case %u: %.*s:", index, static_cast<int>(each.key.ByteCount()),
                each.key.Data());
        for (uint32 number = 0; number < count; ++number) {
            fprintf(stderr, " %.17g", found[number]);
        }

        fprintf(stderr, "\n");
    }
}

// 노드가 오류 하나만, 이 요소의 것으로 알렸는지다.
inline bool IsFailure(const RigExecuteResult& result, RigNodeError error,
                      const RigElementKey& element) noexcept {
    return result.isComplete && result.failureCount == 1 && result.firstFailure.error == error &&
           result.firstFailure.element == element;
}

// 파일마다 있는 표다. 노드마다, 받는 타입마다 한 줄이 넘게 있어야 한다. 빠지면
// RigNodeCoverage_EveryNodeAndTypeHasACase가 실패한다.
Span<const NodeCase> ValueNodeCases() noexcept;
// Not Equal은 표의 결과를 뒤집어 시험한다.
Span<const NodeCase> EqualNodeCases() noexcept;
Span<const NodeCase> SpatialNodeCases() noexcept;
// 모든 타입을 모형과 견주는 배열 노드다.
Span<const StringView> ArrayModelNodes() noexcept;
Span<const StringView> ListPartNodeTests() noexcept;
// 글로 적은 표가 있는 이름 노드인지다.
bool HasNameNodeCase(StringView key) noexcept;
// 계층을 두고 따로 시험하는 노드다.
Span<const StringView> ElementTransformNodeTests() noexcept;
Span<const StringView> ControlNodeTests() noexcept;
Span<const StringView> ParentNodeTests() noexcept;
Span<const StringView> SearchNodeTests() noexcept;
Span<const StringView> MetadataNodeTests() noexcept;
Span<const StringView> BuildNodeTests() noexcept;
Span<const StringView> PoseNodeTests() noexcept;
Span<const StringView> TimeNodeTests() noexcept;
Span<const StringView> RandomNodeTests() noexcept;
Span<const StringView> DebugNodeTests() noexcept;
Span<const StringView> ConstraintNodeTests() noexcept;
Span<const StringView> AimNodeTests() noexcept;
Span<const StringView> TwoBoneNodeTests() noexcept;
Span<const StringView> ChainNodeTests() noexcept;
Span<const StringView> FullBodyNodeTests() noexcept;
Span<const StringView> ChainShapeNodeTests() noexcept;
Span<const StringView> CurveChainNodeTests() noexcept;
Span<const StringView> ListTransformNodeTests() noexcept;
Span<const StringView> HarmonicsNodeTests() noexcept;
Span<const StringView> PendulumNodeTests() noexcept;
Span<const StringView> SpringNodeTests() noexcept;
Span<const StringView> AccumulateNodeTests() noexcept;
Span<const StringView> SampleNodeTests() noexcept;
Span<const StringView> FollowNodeTests() noexcept;
Span<const StringView> ClockNodeTests() noexcept;
Span<const StringView> RbfNodeTests() noexcept;
Span<const StringView> PoseReaderNodeTests() noexcept;
Span<const StringView> SplineNodeTests() noexcept;
Span<const StringView> SplineChainNodeTests() noexcept;
Span<const StringView> CollisionNodeTests() noexcept;
Span<const StringView> AttributeNodeTests() noexcept;
Span<const StringView> ModuleNodeTests() noexcept;
Span<const StringView> CandidateNodeTests() noexcept;

} // namespace rocks::rig_test
