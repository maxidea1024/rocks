#include "../BehaviorTree/BtSpatialRules.h"
#include "EnvQueryDescription.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryItemIterator.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Ai/Eqs/EnvQueryTestDistance.generated.h>
#include <Ai/Eqs/EnvQueryTestDistance.h>
#include <Ai/Eqs/EnvQueryTestDot.generated.h>
#include <Ai/Eqs/EnvQueryTestDot.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ComponentValueChecks.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// AI8a 시험 노드다(UE UEnvQueryTest_Distance·_Dot — Docs/Design/AiRuntime 11.11절).
namespace rocks {

namespace {

// 방향·위치 목록에 하나를 더한다. 할당 실패는 질의 저장 실패로 알린다.
void PushEqsDirection(EnvQueryInstance& query, Array<Vec3d>& values, const Vec3d& value) noexcept {
    if (auto pushed = values.TryPushBack(value); !pushed) {
        query.FailStorage(pushed.Error());
    }
}

// --- Distance ---

class DistanceRuntime final : public EnvQueryRuntimeTest {
public:
    explicit DistanceRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::Low, EnvQueryItemTypeVectorBase::Get()) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const float low = FloatValueMin().Value(bind);
        const float high = FloatValueMax().Value(bind);
        // Item context는 뜻이 없어 받지 않는다(UE — 준비가 실패한다).
        Array<Vec3d> contexts(query.ScratchAllocator());
        if (!query.PrepareContext(distanceTo, contexts)) {
            return;
        }

        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const Vec3d item = ItemLocation(query, it.Index());
            for (const Vec3d& context : contexts) {
                it.SetScore(Purpose(), FilterType(), Measure(item, context), low, high);
            }
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& context,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}{}: to ", NodeName(), ModeText());
        eqs_text::AppendContext(context, distanceTo, out);
    }

    EnvTestDistanceMode mode = EnvTestDistanceMode::Distance3D;
    Guid distanceTo;

private:
    StringView ModeText() const noexcept {
        switch (mode) {
        case EnvTestDistanceMode::Distance2D:
            return " 2D";
        case EnvTestDistanceMode::DistanceZ:
            return " Z";
        case EnvTestDistanceMode::DistanceAbsoluteZ:
            return " absolute Z";
        case EnvTestDistanceMode::Distance3D:
            break;
        }

        return "";
    }

    // UE CalcDistance*: double로 재고 float로 바꾼다.
    float Measure(const Vec3d& item, const Vec3d& context) const noexcept {
        switch (mode) {
        case EnvTestDistanceMode::Distance2D: {
            const double x = context.x - item.x;
            const double y = context.y - item.y;
            return static_cast<float>(math::Sqrt(x * x + y * y));
        }
        case EnvTestDistanceMode::DistanceZ:
            return static_cast<float>(context.z - item.z);
        case EnvTestDistanceMode::DistanceAbsoluteZ:
            return static_cast<float>(math::Abs(context.z - item.z));
        case EnvTestDistanceMode::Distance3D:
            break;
        }

        return static_cast<float>(Distance(item, context));
    }
};

// --- Dot ---

class DotRuntime final : public EnvQueryRuntimeTest {
public:
    explicit DotRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::Low, EnvQueryItemTypeVectorBase::Get()) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const float low = FloatValueMin().Value(bind);
        const float high = FloatValueMax().Value(bind);
        Array<Vec3d> linesA(query.ScratchAllocator());
        Array<Vec3d> linesB(query.ScratchAllocator());
        const bool perItemA = RequiresPerItemUpdates(lineA);
        const bool perItemB = RequiresPerItemUpdates(lineB);
        // Item이 아닌 context 방향은 한 번 모은다(없으면 시험하지 않는다 — UE).
        if (!perItemA) {
            Gather(query, lineA, Vec3d(), Rotator<double>(), linesA);
            if (linesA.IsEmpty()) {
                return;
            }
        }

        if (!perItemB) {
            Gather(query, lineB, Vec3d(), Rotator<double>(), linesB);
            if (linesB.IsEmpty()) {
                return;
            }
        }

        const bool bothRotation =
            lineA.mode == EnvDirectionMode::Rotation && lineB.mode == EnvDirectionMode::Rotation;
        const bool anyRotation =
            lineA.mode == EnvDirectionMode::Rotation || lineB.mode == EnvDirectionMode::Rotation;
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            if (perItemA || perItemB) {
                const Vec3d location = bothRotation ? Vec3d() : ItemLocation(query, it.Index());
                const Rotator<double> rotation =
                    anyRotation ? ItemRotation(query, it.Index()) : Rotator<double>();
                if (perItemA) {
                    linesA.Clear();
                    Gather(query, lineA, location, rotation, linesA);
                }

                if (perItemB) {
                    linesB.Clear();
                    Gather(query, lineB, location, rotation, linesB);
                }
            }

            for (const Vec3d& a : linesA) {
                for (const Vec3d& b : linesB) {
                    float value = mode == EnvTestDotMode::Dot2D
                                      ? static_cast<float>(bt_spatial::CosineAngle2D(a, b))
                                      : static_cast<float>(Dot(a, b));
                    // 무효 방향의 NaN은 0이다(UE).
                    if (math::IsNaN(value)) {
                        value = 0.0f;
                    } else if (absoluteValue) {
                        value = math::Abs(value);
                    }

                    it.SetScore(Purpose(), FilterType(), value, low, high);
                }
            }
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& context,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}{}: ", NodeName(), mode == EnvTestDotMode::Dot2D ? " 2D" : "");
        eqs_text::AppendDirection(context, lineA, out);
        out.Append(" and ");
        eqs_text::AppendDirection(context, lineB, out);
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& context,
                           StringBuilderBase& out) const noexcept override {
        out.Append(absoluteValue ? "absolute, " : "");
        EnvQueryRuntimeTest::DescribeDetailsTo(context, out);
    }

    EnvDirection lineA;
    EnvDirection lineB;
    EnvTestDotMode mode = EnvTestDotMode::Dot3D;
    bool absoluteValue = false;

private:
    static bool RequiresPerItemUpdates(const EnvDirection& line) noexcept {
        return line.mode == EnvDirectionMode::Rotation
                   ? EnvQueryInstance::IsContextPerItem(line.rotation)
                   : EnvQueryInstance::IsContextPerItem(line.lineFrom) ||
                         EnvQueryInstance::IsContextPerItem(line.lineTo);
    }

    // context 위치 목록이다(Item이면 item 위치 하나).
    static void Locations(EnvQueryInstance& query, const Guid& context, const Vec3d& item,
                          Array<Vec3d>& out) noexcept {
        if (EnvQueryInstance::IsContextPerItem(context)) {
            (void)PushEqsDirection(query, out, item);
        } else {
            (void)query.PrepareContext(context, out);
        }
    }

    // UE GatherLineDirections.
    static void Gather(EnvQueryInstance& query, const EnvDirection& line, const Vec3d& item,
                       const Rotator<double>& itemRotation, Array<Vec3d>& out) noexcept {
        if (line.mode == EnvDirectionMode::Rotation) {
            Array<Rotator<double>> rotations(query.ScratchAllocator());
            if (EnvQueryInstance::IsContextPerItem(line.rotation)) {
                if (auto pushed = rotations.TryPushBack(itemRotation); !pushed) {
                    query.FailStorage(pushed.Error());
                }
            } else {
                (void)query.PrepareContext(line.rotation, rotations);
            }

            for (const Rotator<double>& rotation : rotations) {
                (void)PushEqsDirection(query, out, rotation.Vector());
            }

            return;
        }

        Array<Vec3d> from(query.ScratchAllocator());
        Locations(query, line.lineFrom, item, from);
        for (const Vec3d& start : from) {
            if (!IsValidAiLocation(start)) {
                continue;
            }

            Array<Vec3d> to(query.ScratchAllocator());
            Locations(query, line.lineTo, item, to);
            for (const Vec3d& end : to) {
                if (IsValidAiLocation(end)) {
                    (void)PushEqsDirection(query, out, component_checks::SafeNormal(end - start));
                }
            }
        }
    }
};

} // namespace

EnvQueryTestDistance::EnvQueryTestDistance(Allocator& allocator) noexcept
    : EnvQueryTest(allocator), distanceTo(GeneratedType<EnvQueryContextQuerier>::Id()) {
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestDistance::CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    if (auto checked = context.CheckContextType(distanceTo, "distanceTo"); !checked) {
        return Created::Failure(checked.Error());
    }

    auto made =
        UniquePtr<DistanceRuntime>::TryMake(context.NodeAllocator(), context.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->mode = testMode;
    made.Value()->distanceTo = distanceTo;
    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

EnvQueryTestDot::EnvQueryTestDot(Allocator& allocator) noexcept : EnvQueryTest(allocator) {
    lineA.mode = EnvDirectionMode::Rotation;
    lineA.rotation = GeneratedType<EnvQueryContextQuerier>::Id();
    lineB.mode = EnvDirectionMode::TwoPoints;
    lineB.lineFrom = GeneratedType<EnvQueryContextQuerier>::Id();
    lineB.lineTo = GeneratedType<EnvQueryContextItem>::Id();
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestDot::CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    const Guid* contexts[] = {&lineA.lineFrom, &lineA.lineTo, &lineA.rotation,
                              &lineB.lineFrom, &lineB.lineTo, &lineB.rotation};
    const char* names[] = {"lineA.lineFrom", "lineA.lineTo", "lineA.rotation",
                           "lineB.lineFrom", "lineB.lineTo", "lineB.rotation"};
    for (usize index = 0; index < 6; ++index) {
        if (auto checked = context.CheckContextType(*contexts[index], names[index]); !checked) {
            return Created::Failure(checked.Error());
        }
    }

    auto made = UniquePtr<DotRuntime>::TryMake(context.NodeAllocator(), context.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->lineA = lineA;
    made.Value()->lineB = lineB;
    made.Value()->mode = testMode;
    made.Value()->absoluteValue = absoluteValue;
    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

} // namespace rocks
