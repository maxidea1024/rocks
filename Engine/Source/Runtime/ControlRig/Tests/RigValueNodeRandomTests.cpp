#include "RigNodeProbe.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

// 값 노드에 무작위 값을 넣는 시험이다(Docs/Design/ControlRig 10.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_value_node_random_tests_file {

namespace {

using Type = RigValueType;

constexpr double NotNumber = platform::PlatformMath::QuietNaN<double>();
constexpr double Infinite = platform::PlatformMath::Infinity<double>();

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

double AnyNumber(RandomStream& random) noexcept {
    constexpr double Edges[] = {0.0,    -0.0,   1.0,      -1.0,      0.5,       1.0e-9,
                                1.0e-5, 1.0e30, -1.0e200, 1.0e308,   -1.0e308,  2147483648.0,
                                -3.0,   7.25,   Infinite, -Infinite, NotNumber, 5.0e-324};
    constexpr int32 Count = static_cast<int32>(sizeof(Edges) / sizeof(Edges[0]));
    const int32 edge = random.NextInt32InRange(0, Count * 2 - 1);
    return edge < Count ? Edges[edge] : Between(random, -10.0, 10.0);
}

Transform3d AnyTransform(RandomStream& random) noexcept {
    // 절반은 쓸 수 있는 변환이다. 모두 아무 수면 거의 다 거절되어 섞고 쓰는 데까지 가지 못한다.
    if (random.NextInt32InRange(0, 1) == 0) {
        return RandomTransform(random);
    }

    const auto number = [&random]() noexcept { return AnyNumber(random); };
    return Transform3d(Quatd(number(), number(), number(), number()),
                       Vec3d(number(), number(), number()), Vec3d(number(), number(), number()));
}

RigPoseItem AnyPoseItem(RigNodeProbe& probe, RandomStream& random) noexcept {
    RigPoseItem item;
    item.element.key.kind = static_cast<RigElementKind>(random.NextInt32InRange(0, 3));
    item.element.key.name = probe.NameOf(random.NextInt32InRange(0, 2));
    item.local = AnyTransform(random);
    item.global = AnyTransform(random);
    item.angles = Rotator<double>(AnyNumber(random), AnyNumber(random), AnyNumber(random));
    item.curveValue = AnyNumber(random);
    item.hasCurveValue = random.NextInt32InRange(0, 1) == 0;
    return item;
}

bool IsFinitePose(const RigPoseItem& item) noexcept {
    const auto isFinite = [](const Transform3d& value) noexcept {
        return value.rotation.IsFinite() && value.translation.IsFinite() && value.scale.IsFinite();
    };
    return isFinite(item.local) && isFinite(item.global) && item.angles.IsFinite() &&
           math::IsFinite(item.curveValue);
}

// 유한하지만 부모와 곱하면 넘칠 만큼 큰 수가 있는지다.
bool IsHuge(const Transform3d& value) noexcept {
    const auto isHuge = [](double number) noexcept {
        return math::IsFinite(number) && math::Abs(number) > 1.0e60;
    };
    return isHuge(value.translation.x) || isHuge(value.translation.y) ||
           isHuge(value.translation.z) || isHuge(value.scale.x) || isHuge(value.scale.y) ||
           isHuge(value.scale.z);
}

void Randomize(RigNodeProbe& probe, const RigValueSlot& slot, RandomStream& random,
               void* data) noexcept {
    if (slot.Type() == Type::PoseItem) {
        *static_cast<RigPoseItem*>(data) = AnyPoseItem(probe, random);
        return;
    }

    double numbers[10] = {};
    for (double& number : numbers) {
        number = AnyNumber(random);
    }

    switch (slot.Type()) {
    case Type::Int:
        numbers[0] =
            random.NextInt32InRange(0, 3) == 0 ? -2147483648.0 : random.NextInt32InRange(-3, 3);
        break;
    case Type::Name:
    case Type::Element:
        // Element는 종류와 이름이고 Name은 이름뿐이다.
        numbers[0] = random.NextInt32InRange(0, slot.Type() == Type::Element ? 3 : 2);
        numbers[1] = random.NextInt32InRange(0, 2);
        break;
    case Type::Enum:
        numbers[0] = random.NextInt32InRange(0, 3);
        break;
    default:
        break;
    }

    (void)probe.WriteValue(slot.Type(), numbers, data);
}

// 표의 노드와 견줄 수를 한 번에 넣고 첫 출력을 읽는다.
template <typename... Values>
double Evaluate(RigNodeProbe& probe, Values... values) noexcept {
    const double numbers[] = {static_cast<double>(values)...};
    for (uint32 pin = 0; pin < sizeof...(values); ++pin) {
        (void)probe.WriteValue(probe.Input(pin).Type(), numbers + pin, probe.Input(pin).Data());
    }

    CHECK(probe.Run().isComplete);
    double found[10] = {};
    (void)RigNodeProbe::ReadValue(probe.Output(0), found);
    return found[0];
}

bool IsClose(double found, double expected, double scale) noexcept {
    return math::Abs(found - expected) <= 1.0e-9 * math::Max(1.0, scale);
}

// 요소의 핀에 드는 이름마다 종류를 모두 만든다. 컨트롤 둘은 종류가 다르다.
void AddElements(RigNodeProbe& probe) noexcept {
    constexpr RigControlType Controls[] = {RigControlType::Transform, RigControlType::Float};
    constexpr StringView Names[] = {"first", "second"};
    uint32 parent = NoElement;
    for (uint32 index = 0; index < 2; ++index) {
        const uint32 bone = probe.Bone(Names[index], parent, At(1.0, 2.0, 3.0));
        const uint32 pivot = probe.Pivot(Names[index], bone, At(4.0, 0.0, 0.0));
        parent = probe.Control(Names[index], pivot, Controls[index], At(0.0, 5.0, 0.0));
        CHECK(probe.builder.AddCurve(probe.Text(Names[index])));
    }
}

// 받은 값을 그대로 옮기는 노드다. NaN을 넣으면 NaN이 나온다. 계산하거나 요소에 쓰는 노드가 막는다.
bool MovesValues(StringView key) noexcept {
    // Blend Poses는 짝이 없거나 섞지 못한 항목을 A의 것 그대로 낸다. 메타데이터와 애니메이션 속성은
    // 없으면 Default를 그대로 낸다.
    return key.StartsWith("Rig.Array.") || key.StartsWith("Rig.GetMetadata") ||
           key.StartsWith("Rig.GetModuleMetadata") || key == "Rig.GetAnimationAttribute" ||
           key.StartsWith("Rig.BreakPose") || key == "Rig.Math.BreakTransforms" ||
           key == "Rig.Math.MakeVectors" || key == "Rig.Math.BreakVectors" ||
           key == "Rig.FindPoseItem" || key == "Rig.BlendPoses";
}

} // namespace

// 무엇을 넣어도 계산한 결과는 유한하다. 뒤의 노드와 본에 NaN이 번지지 않는다.
TEST(RigValueNodes_ResultsAreAlwaysFinite) {
    RandomStream random(20261228);
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        if (MovesValues(node.type.key)) {
            continue;
        }

        const Type fixed[] = {Type::Float};
        const Span<const Type> types =
            node.type.anyTypes.IsEmpty() ? Span<const Type>(fixed) : node.type.anyTypes;
        for (const Type type : types) {
            RigNodeProbe probe(node.type.key, type);
            AddElements(probe);
            for (uint32 round = 0; round < 200; ++round) {
                for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
                    const RigValueSlot slot = probe.Input(pin);
                    if (!slot.IsArray()) {
                        Randomize(probe, slot, random, slot.Data());
                        continue;
                    }

                    const uint32 count = static_cast<uint32>(random.NextInt32InRange(0, 5));
                    CHECK(slot.Resize(count));
                    for (uint32 item = 0; item < count; ++item) {
                        Randomize(probe, slot, random, slot.Item(item));
                    }
                }

                CHECK(probe.Run().isComplete);
                bool isFinite = true;
                for (uint32 pin = 0; pin < probe.outputs.Size(); ++pin) {
                    const RigValueSlot output = probe.Output(pin);
                    const usize items = output.IsArray() ? output.AsArray().Count() : 1;
                    for (usize item = 0; item < items; ++item) {
                        if (output.Type() == Type::Element || output.Type() == Type::Name) {
                            continue;
                        }

                        const void* const data =
                            output.IsArray() ? output.AsArray().At(static_cast<uint32>(item))
                                             : output.Data();
                        if (output.Type() == Type::PoseItem) {
                            isFinite =
                                isFinite && IsFinitePose(*static_cast<const RigPoseItem*>(data));
                            continue;
                        }

                        double found[10] = {};
                        const uint32 count = RigNodeProbe::ReadValue(output.Type(), data, found);
                        for (uint32 number = 0; number < count; ++number) {
                            isFinite = isFinite && math::IsFinite(found[number]);
                        }
                    }
                }

                CHECK(isFinite);
                if (!isFinite) {
                    fprintf(stderr, "  %.*s, type %u, round %u\n",
                            static_cast<int>(node.type.key.ByteCount()), node.type.key.Data(),
                            static_cast<uint32>(type), round);
                    break;
                }
            }
        }
    }
}

// 무엇을 되돌려도 본에 NaN이 들어가지 않고, 섞은 자세는 A의 것이거나 유한하다.
TEST(RigValueNodes_PosesNeverPoisonTheRig) {
    RandomStream random(4217);
    RigNodeProbe set("Rig.SetPose", Type::Float);
    RigNodeProbe blend("Rig.BlendPoses", Type::Float);
    AddElements(set);
    AddElements(blend);
    uint32 cleanRuns = 0;
    for (uint32 round = 0; round < 2000; ++round) {
        for (RigNodeProbe* const probe : {&set, &blend}) {
            for (uint32 pin = 0; pin < probe->inputs.Size(); ++pin) {
                const RigValueSlot slot = probe->Input(pin);
                if (!slot.IsArray()) {
                    Randomize(*probe, slot, random, slot.Data());
                    continue;
                }

                const uint32 count = static_cast<uint32>(random.NextInt32InRange(0, 6));
                CHECK(slot.Resize(count));
                for (uint32 item = 0; item < count; ++item) {
                    Randomize(*probe, slot, random, slot.Item(item));
                }
            }
        }

        // 아주 큰 수는 받지만 부모와 곱하다 넘칠 수 있다(9.2절). NaN과 무한대는 언제나 막는다.
        bool canOverflow = false;
        for (const RigPoseItem& item : set.Input(0).Values<RigPoseItem>()) {
            canOverflow = canOverflow || IsHuge(item.local) || IsHuge(item.global);
        }

        cleanRuns += set.Run().failureCount == 0 ? 1 : 0;
        for (uint32 element = 0; element < set.hierarchy.ElementCount(); ++element) {
            if (HasRigTransform(set.hierarchy.Kind(element))) {
                const Transform3d local = set.Local(element);
                CHECK(canOverflow || (local.rotation.IsFinite() && local.translation.IsFinite() &&
                                      local.scale.IsFinite()));
            } else {
                CHECK(math::IsFinite(set.hierarchy.CurveValue(element)));
            }
        }

        set.hierarchy.ResetToInitial();
        CHECK(blend.Run().isComplete);
        const Span<const RigPoseItem> from = blend.Input(0).Values<RigPoseItem>();
        const Span<const RigPoseItem> mixed = blend.Output(0).AsArray().Values<RigPoseItem>();
        CHECK(mixed.Size() == from.Size() || mixed.IsEmpty());
        for (usize index = 0; index < mixed.Size(); ++index) {
            CHECK(mixed[index].element == from[index].element);
        }
    }

    CHECK(cleanRuns > 100);
}

// 만들기에서 무엇을 넣어도 계층이 온전하다: 요소마다 이름으로 찾히고, 부모가 먼저인 차례가 있다.
TEST(RigValueNodes_ConstructionKeepsTheHierarchyWhole) {
    RandomStream random(16);
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        if (node.type.kind != RigNodeKind::Execution ||
            !node.type.category.StartsWith("Hierarchy")) {
            continue;
        }

        RigNodeProbe probe(node.type.key, Type::Float, {}, RigEvent::Construction);
        const RigHierarchy& rig = probe.hierarchy;
        for (uint32 round = 0; round < 200; ++round) {
            if (rig.ElementCount() == 0) {
                AddElements(probe);
            }

            for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
                const RigValueSlot slot = probe.Input(pin);
                if (!slot.IsArray()) {
                    Randomize(probe, slot, random, slot.Data());
                    continue;
                }

                const uint32 count = static_cast<uint32>(random.NextInt32InRange(0, 5));
                CHECK(slot.Resize(count));
                for (uint32 item = 0; item < count; ++item) {
                    Randomize(probe, slot, random, slot.Item(item));
                }
            }

            const uint32 before = rig.ElementCount();
            const RigExecuteResult result = probe.Run();
            bool isWhole = result.isComplete;
            // 실패를 알렸으면 요소의 수는 그대로다.
            isWhole = isWhole && (result.failureCount == 0 || rig.ElementCount() == before);
            for (uint32 element = 0; element < rig.ElementCount(); ++element) {
                isWhole = isWhole && rig.Find(rig.Key(element)) == element;
                for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
                    isWhole = isWhole && rig.ParentRank(element, pose) < rig.ElementCount();
                    for (uint32 index = 0; index < rig.ParentCount(element); ++index) {
                        isWhole =
                            isWhole && (!rig.ParentWeight(element, index, pose).AffectsAny() ||
                                        rig.ParentRank(rig.Parent(element, index), pose) <
                                            rig.ParentRank(element, pose));
                    }
                }
            }

            CHECK(isWhole);
            if (!isWhole) {
                fprintf(stderr, "  %.*s, round %u\n", static_cast<int>(node.type.key.ByteCount()),
                        node.type.key.Data(), round);
                break;
            }
        }
    }
}

// UE FMath::Wrap과 FRigVMFunction_MathDoubleRemap의 식을 옮긴 것과 견준다.
TEST(RigValueNodes_WrapAndRemapFollowUnreal) {
    RandomStream random(11);
    RigNodeProbe wrap("Rig.Math.Wrap", Type::Float);
    RigNodeProbe remap("Rig.Math.Remap", Type::Float);
    for (uint32 round = 0; round < 2000; ++round) {
        const double value = Between(random, -50.0, 50.0);
        const double minimum = Between(random, -10.0, 0.0);
        const double maximum = Between(random, 0.1, 10.0);
        const double size = maximum - minimum;
        double wrapped = value;
        if (value < minimum) {
            const double rest = math::Fmod(minimum - value, size);
            wrapped = rest != 0.0 ? maximum - rest : minimum;
        } else if (value > maximum) {
            const double rest = math::Fmod(value - maximum, size);
            wrapped = rest != 0.0 ? minimum + rest : maximum;
        }

        CHECK(IsClose(Evaluate(wrap, value, minimum, maximum), wrapped, 50.0));

        const double low = Between(random, -10.0, 10.0);
        const double high = Between(random, -10.0, 10.0);
        const bool isClamped = random.NextInt32InRange(0, 1) != 0;
        double ratio = (value - minimum) / size;
        ratio = isClamped ? math::Min(math::Max(ratio, 0.0), 1.0) : ratio;
        CHECK(IsClose(Evaluate(remap, value, minimum, maximum, low, high, isClamped),
                      low + (high - low) * ratio, 200.0));
    }
}

// 각으로 만든 삼각형의 변을 넣으면 그 각이 나온다.
TEST(RigValueNodes_LawOfCosinesInvertsTriangles) {
    RandomStream random(12);
    RigNodeProbe triangle("Rig.Math.LawOfCosines", Type::Float);
    for (uint32 round = 0; round < 1000; ++round) {
        const double alpha = Between(random, 0.1, 1.5);
        const double beta = Between(random, 0.1, 1.5);
        const double gamma = math::Pi<double> - alpha - beta;
        const double size = Between(random, 0.01, 1000.0);
        CHECK(IsClose(Evaluate(triangle, size * math::Sin(alpha), size * math::Sin(beta),
                               size * math::Sin(gamma)),
                      alpha, 10.0));
        CHECK(IsClose(triangle.Output(1).Get<double>(), beta, 10.0));
        CHECK(IsClose(triangle.Output(2).Get<double>(), gamma, 10.0));
        CHECK(triangle.Output(3).Get<bool>());
    }
}

TEST(RigValueNodes_VectorsFollowTheirMeaning) {
    RandomStream random(13);
    RigNodeProbe angle("Rig.Math.AngleBetween", Type::Vec3);
    RigNodeProbe reflect("Rig.Math.ReflectVector", Type::Vec3);
    RigNodeProbe bezier("Rig.Math.Bezier", Type::Vec3);
    const auto vector = [&random]() noexcept {
        return Vec3d(Between(random, -9.0, 9.0), Between(random, -9.0, 9.0),
                     Between(random, -9.0, 9.0));
    };
    for (uint32 round = 0; round < 500; ++round) {
        // 돌린 각이 그대로 나온다.
        const Vec3d start = vector();
        const auto axis = Quatd::TryFromAxisAngle(Cross(start, vector()), 1.0);
        const double turned = Between(random, 0.0, math::Pi<double>);
        if (!axis) {
            continue;
        }

        const Vec3d direction(axis.Value().x, axis.Value().y, axis.Value().z);
        const auto turn = Quatd::TryFromAxisAngle(direction, turned);
        REQUIRE(turn);
        angle.Input(0).Get<Vec3d>() = start;
        angle.Input(1).Get<Vec3d>() = turn.Value().RotateVector(start) * 2.5;
        CHECK(angle.Run().failureCount == 0);
        CHECK(IsClose(angle.Output(0).Get<double>(), turned, 100.0));

        // 두 번 뒤집으면 제자리다.
        const Vec3d normal = vector();
        reflect.Input(0).Get<Vec3d>() = start;
        reflect.Input(1).Get<Vec3d>() = normal;
        CHECK(reflect.Run().failureCount == 0);
        const Vec3d flipped = reflect.Output(0).Get<Vec3d>();
        CHECK(IsClose(Dot(flipped, normal), -Dot(start, normal), 1000.0));
        reflect.Input(0).Get<Vec3d>() = flipped;
        CHECK(reflect.Run().failureCount == 0);
        CHECK((reflect.Output(0).Get<Vec3d>() - start).GetAbs().MaxComponent() < 1.0e-9);

        // 다항식으로 편 곡선과 그 미분이다.
        Vec3d points[4];
        for (uint32 index = 0; index < 4; ++index) {
            points[index] = vector();
            bezier.Input(index).Get<Vec3d>() = points[index];
        }

        const double t = random.NextDouble01();
        const double rest = 1.0 - t;
        bezier.Input(4).Get<double>() = t;
        CHECK(bezier.Run().failureCount == 0);
        const Vec3d place = points[0] * (rest * rest * rest) + points[1] * (3.0 * rest * rest * t) +
                            points[2] * (3.0 * rest * t * t) + points[3] * (t * t * t);
        const Vec3d slope = (points[1] - points[0]) * (rest * rest) +
                            (points[2] - points[1]) * (2.0 * rest * t) +
                            (points[3] - points[2]) * (t * t);
        CHECK((bezier.Output(0).Get<Vec3d>() - place).GetAbs().MaxComponent() < 1.0e-9);
        const Vec3d tangent = bezier.Output(1).Get<Vec3d>();
        CHECK(IsClose(Dot(tangent, tangent), 1.0, 1.0));
        CHECK(Cross(tangent, slope).GetAbs().MaxComponent() < 1.0e-8 && Dot(tangent, slope) > 0.0);
    }
}

// 두 회전이 아주 가까워도, 비율이 0에서 1 밖이어도 각은 비율에 비례한다.
TEST(RigValueNodes_RotationsMixInProportion) {
    RandomStream random(14);
    RigNodeProbe lerp("Rig.Math.Lerp", Type::Quaternion);
    for (uint32 round = 0; round < 1000; ++round) {
        const Vec3d axis(Between(random, -1.0, 1.0), Between(random, -1.0, 1.0), 1.5);
        const auto start =
            Quatd::TryFromAxisAngle(Vec3d(1.0, 2.0, 3.0), Between(random, -3.0, 3.0));
        const double angle = Between(random, 0.0, round % 2 == 0 ? 0.1 : 3.1);
        const double ratio = Between(random, -20.0, 20.0);
        const auto turn = Quatd::TryFromAxisAngle(axis, angle);
        const auto mixed =
            Quatd::TryFromAxisAngle(axis, math::Fmod(angle * ratio, math::TwoPi<double>));
        REQUIRE(start && turn && mixed);
        lerp.Input(0).Get<Quatd>() = start.Value();
        lerp.Input(1).Get<Quatd>() = turn.Value() * start.Value();
        lerp.Input(2).Get<double>() = ratio;
        CHECK(lerp.Run().failureCount == 0);
        const Vec3d probe(3.0, -2.0, 5.0);
        CHECK((lerp.Output(0).Get<Quatd>().RotateVector(probe) -
               (mixed.Value() * start.Value()).RotateVector(probe))
                  .GetAbs()
                  .MaxComponent() < 1.0e-6);
    }
}

// 노드마다 한 번 돈 뒤에는 할당하지 않는다.
TEST(RigValueNodes_NothingAllocatesAfterTheFirstRun) {
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        RigNodeProbe probe(node.type.key,
                           node.type.anyTypes.IsEmpty() ? Type::Float : node.type.anyTypes[0]);
        for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
            CHECK(!probe.Input(pin).IsArray() || probe.Input(pin).Resize(3));
        }

        CHECK(probe.Run().isComplete);
        const uint64 attempts = probe.counting.Attempts();
        CHECK(attempts != 0);
        for (uint32 run = 0; run < 3; ++run) {
            CHECK(probe.Run().isComplete);
        }

        CHECK(probe.counting.Attempts() == attempts);
    }
}

// 앞의 결과가 남지 않는다.
TEST(RigValueNodes_RunsDoNotKeepResults) {
    RigNodeProbe divide("Rig.Math.Divide", Type::Vec3);
    divide.Input(0).Get<Vec3d>() = Vec3d(2.0, 4.0, 6.0);
    divide.Input(1).Get<Vec3d>() = Vec3d(2.0, 2.0, 2.0);
    CHECK(divide.Run().failureCount == 0);
    CHECK(divide.Output(0).Get<Vec3d>() == Vec3d(1.0, 2.0, 3.0));
    divide.Input(1).Get<Vec3d>() = Vec3d(2.0, 0.0, 2.0);
    CHECK(divide.Run().firstFailure.error == RigNodeError::InvalidValue);
    CHECK(divide.Output(0).Get<Vec3d>() == Vec3d::Zero());
}

} // namespace rig_value_node_random_tests_file
