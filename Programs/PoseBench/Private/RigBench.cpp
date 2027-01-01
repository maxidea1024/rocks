#include "BenchTiming.h"
#include "RigBench.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <stdio.h>

namespace rocks::pose_bench {

namespace rig_bench {

// 조립 rig의 모듈의 수다.
constexpr uint32 LimbCount = 20;
// 한 회차에 적어도 이만큼 실행한다. 시계의 눈금이 한 번의 값에 섞이지 않게 한다.
constexpr uint32 RunsPerRound = 400;

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Connector = RigElementKind::Connector;

Transform3d At(double x, double y, double z) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

// 이름을 만든다. 실패는 한꺼번에 본다.
class Names {
public:
    Names(NamePool& pool, Allocator& allocator) noexcept : pool_(pool), text_(allocator) {
    }

    // limb가 LimbCount면 숫자를 붙이지 않는다. 예: ("goal", 3)은 "goal_n3"
    Name Make(StringView text, uint32 limb = LimbCount) noexcept {
        text_.Clear();
        const auto built =
            limb == LimbCount ? text_.TryAppend(text) : text_.TryAppendFormat("{}_n{}", text, limb);
        return Intern(built.IsOk());
    }

    // 예: (3, "goal")은 "limb_n3/goal"
    Name Full(uint32 limb, StringView text) noexcept {
        text_.Clear();
        return Intern(text_.TryAppendFormat("limb_n{}/{}", limb, text).IsOk());
    }

    NamePool& Pool() const noexcept {
        return pool_;
    }

    bool isOk = true;

private:
    Name Intern(bool isBuilt) noexcept {
        auto name = pool_.TryIntern(text_.View());
        isOk = isOk && isBuilt && name;
        return name ? name.Value() : Name();
    }

    NamePool& pool_;
    StringBuilder<> text_;
};

// 노드를 차례로 부르는 Forward 이벤트 하나를 적는다. 이름을 준 핀만 값을 바꾸고 나머지는
// 기본값이다.
class Writer {
public:
    // 핀 하나에 주는 값이다.
    struct Given {
        StringView pin;
        RigOperand value;
    };

    explicit Writer(Names& names, Allocator& allocator) noexcept
        : names_(names), allocator_(allocator), instructions_(allocator), operands_(allocator),
          constants_(allocator), numbers_(allocator), texts_(allocator), works_(allocator),
          nodes_(allocator) {
    }

    RigOperand Element(RigElementKind kind, Name name) noexcept {
        RigPinDefault value;
        value.numbers[0] = static_cast<double>(kind);
        return Constant(RigValueType::Element, value, name);
    }

    // 첫 값 출력을 돌려준다.
    template <usize Count>
    RigOperand Call(StringView key, const Given (&given)[Count]) noexcept {
        RigOperand output;
        const RegisteredRigNode* const node = EngineRigNodes().Find(key);
        RigNodePinList pins(allocator_);
        isOk_ = isOk_ && node != nullptr &&
                CollectRigNodePins(node->type, Span<const uint8>(), allocator_, pins);
        if (!isOk_) {
            return output;
        }

        const auto first = static_cast<uint32>(operands_.Size());
        for (const RigNodePin& pin : pins.View()) {
            if (pin.kind == RigPinKind::Execution) {
                continue;
            }

            RigOperand value;
            if (pin.direction == RigPinDirection::Output) {
                isOk_ = isOk_ && works_.TryPushBack(RigProgramWork{pin.type, pin.isArray});
                value =
                    RigOperand::Make(RigOperandTable::Work, static_cast<uint32>(works_.Size() - 1));
                output = output == RigOperand() ? value : output;
            } else {
                value = Constant(pin.type, pin.defaultValue, Name());
                for (const Given& each : given) {
                    value = each.pin == pin.key ? each.value : value;
                }
            }

            isOk_ = isOk_ && operands_.TryPushBack(value);
        }

        RigProgramNode called;
        called.key = node->type.key;
        called.version = node->type.version;
        isOk_ = isOk_ && nodes_.TryPushBack(called);
        Emit(RigOpcode::Call, static_cast<uint32>(nodes_.Size() - 1), first);
        return output;
    }

    // 실패하면 비어 있다.
    SharedPtr<const RigProgram> Finish() noexcept {
        Emit(RigOpcode::End, 0, 0);
        RigProgramEvent forward;
        RigProgramTables tables;
        tables.instructions = instructions_.View();
        tables.operands = operands_.View();
        tables.constants = constants_.View();
        tables.numbers = numbers_.View();
        tables.names = texts_.View();
        tables.works = works_.View();
        tables.nodes = nodes_.View();
        tables.events = Span<const RigProgramEvent>(&forward, 1);
        auto made = SharedPtr<RigProgram>::TryMake(allocator_, allocator_);
        if (!isOk_ || !made || !made.Value()->Link(tables, EngineRigNodes(), names_.Pool())) {
            return SharedPtr<const RigProgram>();
        }

        return SharedPtr<const RigProgram>(Move(made.Value()));
    }

private:
    RigOperand Constant(RigValueType type, const RigPinDefault& value, Name name) noexcept {
        const RigValueLayout layout = RigValueLayoutOf(type);
        RigProgramConstant constant;
        constant.type = type;
        constant.firstNumber = static_cast<uint32>(numbers_.Size());
        isOk_ = isOk_ && numbers_.TryAppend(Span<const double>(value.numbers, layout.numberCount));
        // 이름과 요소의 마지막 수는 이름의 번호다.
        if (type == RigValueType::Element || type == RigValueType::Name) {
            isOk_ = isOk_ && texts_.TryPushBack(name);
            if (isOk_) {
                numbers_[numbers_.Size() - 1] = static_cast<double>(texts_.Size() - 1);
            }
        }

        isOk_ = isOk_ && constants_.TryPushBack(constant);
        return RigOperand::Make(RigOperandTable::Constant,
                                static_cast<uint32>(constants_.Size() - 1));
    }

    void Emit(RigOpcode opcode, uint32 first, uint32 second) noexcept {
        isOk_ = isOk_ && instructions_.TryPushBack(RigInstruction{opcode, first, second, 0});
    }

    Names& names_;
    Allocator& allocator_;
    Array<RigInstruction> instructions_;
    Array<RigOperand> operands_;
    Array<RigProgramConstant> constants_;
    Array<double> numbers_;
    Array<Name> texts_;
    Array<RigProgramWork> works_;
    Array<RigProgramNode> nodes_;
    bool isOk_ = true;
};

// 다리 하나의 일이다: 목표를 읽어 다리를 굽히고, 발목을 읽어 발끝을 돌리고, 목표를 발에 놓는다.
struct LimbParts {
    RigOperand hip;
    RigOperand knee;
    RigOperand ankle;
    RigOperand toe;
    RigOperand goal;
};

void WriteLimb(Writer& writer, const LimbParts& limb) noexcept {
    const RigOperand goal = writer.Call("Rig.GetTransform", {{"Item", limb.goal}});
    (void)writer.Call(
        "Rig.TwoBoneIK",
        {{"Upper", limb.hip}, {"Lower", limb.knee}, {"End", limb.ankle}, {"Target", goal}});
    const RigOperand ankle = writer.Call("Rig.GetTransform", {{"Item", limb.ankle}});
    (void)writer.Call("Rig.SetTransform", {{"Item", limb.toe}, {"Value", ankle}});
    (void)writer.Call("Rig.SetTransform", {{"Item", limb.goal}, {"Value", goal}});
}

// 다리의 본들이다. 두 rig가 같다.
bool AddBones(RigHierarchyBuilder& builder, Names& names, uint32 limb) noexcept {
    const auto hip = builder.AddBone(names.Make("hip", limb), 0, At(10.0 * limb, 0.0, 100.0));
    const auto knee = hip ? builder.AddBone(names.Make("knee", limb), hip.Value(), At(0, 5, -45))
                          : Result<uint32>::Failure(hip.Error());
    const auto ankle =
        knee ? builder.AddBone(names.Make("ankle", limb), knee.Value(), At(0, -5, -45))
             : Result<uint32>::Failure(knee.Error());
    return ankle &&
           builder.AddBone(names.Make("toe", limb), ankle.Value(), At(0.0, 15.0, 0.0)).IsOk();
}

constexpr double GoalPlace[] = {3.0, 12.0, 25.0};

// 보통 rig다. 요소의 이름에 다리의 번호가 있다.
bool MakePlain(Names& names, uint32 limbs, Allocator& allocator, ControlRigData& out) noexcept {
    RigHierarchyBuilder builder(out.hierarchy);
    Writer writer(names, allocator);
    bool isOk = builder.AddBone(names.Make("root"), RigHierarchy::NoElement, At(0, 0, 0)).IsOk();
    for (uint32 limb = 0; isOk && limb < limbs; ++limb) {
        isOk = AddBones(builder, names, limb);
    }

    for (uint32 limb = 0; isOk && limb < limbs; ++limb) {
        const Name goal = names.Make("goal", limb);
        isOk = builder.AddPivot(goal, 0, At(10.0 * limb + GoalPlace[0], GoalPlace[1], GoalPlace[2]))
                   .IsOk();
        WriteLimb(writer,
                  {writer.Element(Bone, names.Make("hip", limb)),
                   writer.Element(Bone, names.Make("knee", limb)),
                   writer.Element(Bone, names.Make("ankle", limb)),
                   writer.Element(Bone, names.Make("toe", limb)), writer.Element(Pivot, goal)});
    }

    out.program = writer.Finish();
    return isOk && names.isOk && out.program;
}

constexpr StringView Connectors[] = {"hip", "knee", "ankle", "toe"};

// 모듈 rig다. 본은 커넥터로 받고 목표는 자기 것이다.
SharedPtr<const ControlRigModuleRig> MakeLimb(Names& names, Allocator& allocator) noexcept {
    using Made = SharedPtr<const ControlRigModuleRig>;
    auto made = SharedPtr<ControlRigModuleRig>::TryMake(allocator, allocator);
    if (!made) {
        return Made();
    }

    ControlRigModuleRig& rig = *made.Value();
    Writer writer(names, allocator);
    WriteLimb(writer, {writer.Element(Connector, names.Make("hip")),
                       writer.Element(Connector, names.Make("knee")),
                       writer.Element(Connector, names.Make("ankle")),
                       writer.Element(Connector, names.Make("toe")),
                       writer.Element(Pivot, names.Make("goal"))});
    rig.program = writer.Finish();
    bool isOk = static_cast<bool>(rig.program);
    for (const StringView connector : Connectors) {
        isOk = isOk && rig.connectors.TryPushBack({names.Make(connector), false, false, false});
    }

    ControlRigElement goal(allocator);
    goal.kind = Pivot;
    goal.name = names.Make("goal");
    // hip에서 본 자리다.
    goal.transform = At(GoalPlace[0], GoalPlace[1], GoalPlace[2] - 100.0);
    ControlRigParent parent;
    parent.kind = Connector;
    parent.name = names.Make("hip");
    isOk = isOk && goal.parents.TryPushBack(parent) && rig.elements.TryPushBack(Move(goal));
    return isOk ? Made(Move(made.Value())) : Made();
}

bool MakeModular(Names& names, uint32 limbs, Allocator& allocator, ControlRigData& out) noexcept {
    RigHierarchyBuilder builder(out.hierarchy);
    Writer writer(names, allocator);
    out.program = writer.Finish();
    const SharedPtr<const ControlRigModuleRig> rig = MakeLimb(names, allocator);
    bool isOk = out.program && rig &&
                builder.AddBone(names.Make("root"), RigHierarchy::NoElement, At(0, 0, 0)).IsOk();
    for (uint32 limb = 0; isOk && limb < limbs; ++limb) {
        isOk = AddBones(builder, names, limb);
    }

    for (uint32 limb = 0; isOk && limb < limbs; ++limb) {
        ControlRigModuleData module(allocator);
        module.name = names.Make("limb", limb);
        module.entry = limb;
        module.rig = rig;
        isOk = module.elementNames.TryPushBack(names.Full(limb, "goal")).IsOk() &&
               builder.AddModule(module.name, RigHierarchy::NoModule).IsOk();
        for (const StringView connector : Connectors) {
            const RigElementKey bone{Bone, names.Make(connector, limb)};
            isOk = isOk && module.connections.Add(names.Make(connector),
                                                  Span<const RigElementKey>(&bone, 1));
        }

        isOk = isOk && out.modules.TryPushBack(Move(module));
    }

    return isOk && names.isOk;
}

// 발목이 모인 자리다. 두 rig가 같은 일을 했는지 본다.
double AnkleSum(ControlRigInstance& rig, Names& names, uint32 limbs) noexcept {
    double sum = 0.0;
    for (uint32 limb = 0; limb < limbs; ++limb) {
        const uint32 ankle = rig.Hierarchy().Find({Bone, names.Make("ankle", limb)});
        const Transform3d place = rig.Hierarchy().Transform(ankle, RigSpace::Global);
        sum += place.translation.x + 2.0 * place.translation.y + 3.0 * place.translation.z;
    }

    return sum;
}

class RigCase {
public:
    RigCase(BenchAllocator& allocator, Names& names, uint32 limbs) noexcept
        : allocator_(allocator), names_(names), rigs_(allocator), limbs_(limbs) {
    }

    bool Run(const char* name, const SharedPtr<const ControlRigData>& data, uint32 count,
             uint32 rounds, double& ankles) noexcept {
        rigs_.Clear();
        const uint64 before = allocator_.LiveBytes();
        while (rigs_.Size() < count) {
            auto made = UniquePtr<ControlRigInstance>::TryMake(allocator_, allocator_);
            if (!made || !made.Value()->Bind(data, SharedPtr<const ControlRigBones>()) ||
                !made.Value()->Execute(RigEvent::Construction, RigExecuteInput{}).isComplete ||
                !rigs_.TryPushBack(Move(made.Value()))) {
                return false;
            }
        }

        const uint64 bytes = (allocator_.LiveBytes() - before) / count;
        const uint32 turns = math::Max(1u, RunsPerRound / count);
        // 첫 회차는 캐시를 데우고 자리를 잡는다.
        if (!RunAll(turns)) {
            return false;
        }

        ankles = AnkleSum(*rigs_[0], names_, limbs_);
        const auto measure = [&](auto&& work) noexcept {
            return Measure(allocator_, rounds, uint64{count} * turns, work);
        };
        // 시간을 모으는 배열의 할당은 재는 동안의 것과 따로 센다.
        const uint64 first = allocator_.AllocationCount();
        (void)measure([](uint32) noexcept {});
        const uint64 second = allocator_.AllocationCount();
        bool isOk = true;
        const BenchTiming run = measure([&](uint32) noexcept { isOk = RunAll(turns) && isOk; });
        const bool isQuiet = allocator_.AllocationCount() - second == second - first;
        const BenchTiming construct = measure([&](uint32) noexcept {
            for (uint32 turn = 0; turn < turns; ++turn) {
                for (const UniquePtr<ControlRigInstance>& rig : rigs_) {
                    isOk =
                        rig->Execute(RigEvent::Construction, RigExecuteInput{}).isComplete && isOk;
                }
            }
        });
        printf("  %-10s %2u limbs %5u characters: run %8.3f us (median %8.3f), construct %8.3f us, "
               "%6llu bytes%s\n",
               name, limbs_, count, run.minimum, run.median, construct.minimum,
               static_cast<unsigned long long>(bytes), isQuiet ? "" : "  ALLOCATES");
        return isOk && isQuiet;
    }

private:
    bool RunAll(uint32 turns) noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 1.0 / 60.0;
        bool isOk = true;
        for (uint32 turn = 0; turn < turns; ++turn) {
            for (const UniquePtr<ControlRigInstance>& rig : rigs_) {
                const RigExecuteResult result = rig->Execute(RigEvent::Forward, input);
                isOk = isOk && result.isComplete && result.failureCount == 0;
            }
        }

        return isOk;
    }

    BenchAllocator& allocator_;
    Names& names_;
    Array<UniquePtr<ControlRigInstance>> rigs_;
    uint32 limbs_ = 0;
};

} // namespace rig_bench

bool MeasureRig(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept {
    using namespace rig_bench;
    NamePool pool(allocator);
    if (!pool.Initialize()) {
        return false;
    }

    Names names(pool, allocator);
    printf("Control rig, one forward event per character:\n");
    for (const uint32 limbs : {1u, LimbCount}) {
        double ankles[2] = {};
        for (const bool isModular : {false, true}) {
            auto data = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
            if (!data || !(isModular ? MakeModular(names, limbs, allocator, *data.Value())
                                     : MakePlain(names, limbs, allocator, *data.Value()))) {
                printf("  the rig cannot be made\n");
                return false;
            }

            const SharedPtr<const ControlRigData> shared(Move(data.Value()));
            RigCase measured(allocator, names, limbs);
            for (const uint32 count : {1u, characters}) {
                if (!measured.Run(isModular ? "modular" : "plain", shared, count, rounds,
                                  ankles[isModular ? 1 : 0])) {
                    printf("  failed\n");
                    return false;
                }
            }
        }

        if (math::Abs(ankles[0] - ankles[1]) > 1.0e-6) {
            printf("  the rigs did different work: %.9f and %.9f\n", ankles[0], ankles[1]);
            return false;
        }
    }

    return true;
}

} // namespace rocks::pose_bench
