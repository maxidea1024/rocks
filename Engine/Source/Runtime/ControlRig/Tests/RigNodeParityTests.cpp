#include "RigNodeParityScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/RigPoseItem.h>
#include <Core/Math/RandomStream.h>

#include <stdio.h>

// 엔진의 노드를 모두 혼자와 모듈로 돌려 견준다(Docs/Design/ControlRig 18.13절). 난수로 고른 같은
// 입력에 결과, 오류, 계층이 비트까지 같아야 한다. 다른 것은 이름 앞에 붙은 모듈의 이름뿐이다.
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_node_parity_tests_file {

using Kind = RigElementKind;
using Scene = RigNodeParityScene;

// 입력에 적는 요소의 이름이다. 앞의 Usable개는 있는 요소이고, 뒤는 없는 것과 커넥터다.
struct Written {
    Kind kind;
    StringView name;
};

constexpr Written Items[] = {
    {Kind::Bone, "root"},      {Kind::Bone, "b0"},        {Kind::Bone, "b1"},
    {Kind::Bone, "b2"},        {Kind::Bone, "b3"},        {Kind::Control, "c0"},
    {Kind::Control, "c1"},     {Kind::Pivot, "p0"},       {Kind::Socket, "s0"},
    {Kind::Pivot, "p1"},       {Kind::Curve, "u0"},       {Kind::Bone, "missing"},
    {Kind::Connector, "base"}, {Kind::Connector, "many"}, {Kind::Connector, "lost"},
};
constexpr uint32 Usable = 11;

// 모듈은 바탕의 요소를 뺄 수 없으므로(18.7절) 자기 요소만 준다.
constexpr Written OwnItems[] = {
    {Kind::Bone, "b0"},    {Kind::Bone, "b1"},  {Kind::Bone, "b2"},   {Kind::Bone, "b3"},
    {Kind::Control, "c0"}, {Kind::Pivot, "p0"}, {Kind::Socket, "s0"}, {Kind::Bone, "missing"},
};

// 부모가 둘인 요소와 그 부모들이다. 아무 요소나 주면 부모의 목록이 맞는 일이 거의 없다.
constexpr Written ParentItems[] = {{Kind::Pivot, "p1"}, {Kind::Control, "c0"}, {Kind::Bone, "b1"}};

constexpr StringView Names[] = {"",     "b1",   "c0",    "u0",    "tag", "length",
                                "base", "many", "fresh", "first", "b",   "u"};

// 모듈인지에 따라 답이 달라야 하는 노드다. RigModuleReadNodeTests.cpp가 시험한다. Remove All
// Items는 모듈에서 바탕의 요소를 두며, RigModuleNodeTests.cpp가 시험한다.
bool DiffersInModules(StringView key) noexcept {
    for (const StringView each : {"Rig.GetModuleName", "Rig.GetItemModule", "Rig.GetModuleItems",
                                  "Rig.IsInThisModule", "Rig.RemoveAllItems"}) {
        if (key == each) {
            return true;
        }
    }

    return false;
}

// 두 장면에 같은 값을 적는다.
struct ParityPair {
    ParityPair(const RigNodeType& node, RigValueType type, RigEvent event, uint64 seed) noexcept
        : alone(node.key, type, event, false), module(node.key, type, event, true), random(seed),
          pins(alone.allocator) {
        if (node.key == StringView("Rig.RemoveItem")) {
            items = OwnItems;
        } else if (node.key == StringView("Rig.SetParentWeights")) {
            items = ParentItems;
        }

        CHECK(CollectRigNodePins(node, {}, alone.allocator, pins));
    }

    double Number(double range) noexcept {
        return (random.NextDouble01() * 2.0 - 1.0) * range;
    }

    uint32 Below(uint32 count) noexcept {
        return random.NextUInt32Below(count);
    }

    template <typename T>
    static void Put(void* left, void* right, const T& value) noexcept {
        *static_cast<T*>(left) = value;
        *static_cast<T*>(right) = value;
    }

    void GiveItem(void* left, void* right) noexcept {
        // 대부분은 쓸 수 있는 요소다.
        const uint32 all = static_cast<uint32>(items.Size());
        const Written& item = items[Below(Below(4) == 0 || all < Usable ? all : Usable)];
        *static_cast<RigElementRef*>(left) =
            RigElementRef{RigElementKey{item.kind, alone.Text(item.name)}};
        *static_cast<RigElementRef*>(right) =
            RigElementRef{RigElementKey{item.kind, module.Text(item.name)}};
    }

    void Give(const RigNodePin& pin, RigValueType type, void* left, void* right) noexcept {
        switch (type) {
        case RigValueType::Bool:
            Put(left, right, Below(2) == 0);
            break;
        case RigValueType::Int:
            Put(left, right, static_cast<int32>(Below(6)) - 1);
            break;
        case RigValueType::Enum: {
            // Any 핀은 어느 열거형인지 모른다.
            if (pin.enumType == nullptr) {
                Put(left, right, static_cast<int32>(Below(4)));
                break;
            }

            const auto& values = pin.enumType().values;
            Put(left, right,
                static_cast<int32>(values[Below(static_cast<uint32>(values.Size()))].value));
            break;
        }
        case RigValueType::Float:
            Put(left, right, Below(3) == 0 ? random.NextDouble01() : Number(20.0));
            break;
        case RigValueType::Name: {
            const StringView name = Names[Below(12)];
            *static_cast<Name*>(left) = name.IsEmpty() ? Name() : alone.Text(name);
            *static_cast<Name*>(right) = name.IsEmpty() ? Name() : module.Text(name);
            break;
        }
        case RigValueType::Vec2:
            Put(left, right, Vec2d(Number(5.0), Number(5.0)));
            break;
        case RigValueType::Vec3:
            Put(left, right, Vec3d(Number(9.0), Number(9.0), Number(9.0)));
            break;
        case RigValueType::Rotator:
            Put(left, right, Rotator<double>(Number(80.0), Number(170.0), Number(170.0)));
            break;
        case RigValueType::Quaternion:
            Put(left, right, RandomTransform(random).rotation);
            break;
        case RigValueType::Transform:
            Put(left, right, RandomTransform(random));
            break;
        case RigValueType::Color:
            Put(left, right, LinearColor(0.25f, static_cast<float>(random.NextDouble01()), 1.0f));
            break;
        case RigValueType::Element:
            GiveItem(left, right);
            break;
        case RigValueType::PoseItem: {
            auto& own = *static_cast<RigPoseItem*>(left);
            auto& other = *static_cast<RigPoseItem*>(right);
            own.local = RandomTransform(random);
            own.global = RandomTransform(random);
            own.hasCurveValue = Below(2) == 0;
            own.curveValue = own.hasCurveValue ? Number(2.0) : 0.0;
            other = own;
            GiveItem(&own.element, &other.element);
            break;
        }
        }
    }

    void GiveInputs(RigValueType any) noexcept {
        uint32 inputIndex = 0;
        uint32 outputIndex = 0;
        // 나란한 배열은 길이가 같아야 하는 노드가 있어 절반은 같은 길이다.
        const uint32 sharedCount = Below(5);
        const bool isShared = Below(2) == 0;
        for (const RigNodePin& pin : pins.View()) {
            if (pin.kind == RigPinKind::Execution) {
                continue;
            }

            // InOut 핀의 값은 노드가 읽고 고친다. 프로브는 출력으로 센다.
            const bool isInput = pin.direction == RigPinDirection::Input;
            const uint32 index = isInput ? inputIndex++ : outputIndex++;
            if (pin.direction == RigPinDirection::Output) {
                continue;
            }

            const RigValueType type = pin.kind == RigPinKind::Any ? any : pin.type;
            const RigValueSlot left = isInput ? alone.Input(index) : alone.Output(index);
            const RigValueSlot right = isInput ? module.Input(index) : module.Output(index);
            // 기본값도 남겨 둔다. 기본값에서만 하는 일이 있다.
            if (Below(4) == 0) {
                continue;
            }

            if (!left.IsArray()) {
                Give(pin, type, left.Data(), right.Data());
                continue;
            }

            const uint32 count = isShared ? sharedCount : Below(5);
            CHECK(left.Resize(count) && right.Resize(count));
            for (uint32 item = 0; item < count; ++item) {
                Give(pin, type, left.Item(item), right.Item(item));
            }
        }
    }

    // 모듈의 이름을 떼면 같은 이름인지다.
    bool IsSameName(Name left, Name right) noexcept {
        if (left.IsNone() || right.IsNone()) {
            return left.IsNone() == right.IsNone();
        }

        const auto own = alone.names.Acquire(left);
        const auto other = module.names.Acquire(right);
        CHECK(own && other);
        const StringView text = other.Value().View();
        const usize prefix = RigModuleNameOf(text) == StringView("own") ? 4 : 0;
        return own.Value().View() == StringView(text.Data() + prefix, text.ByteCount() - prefix);
    }

    bool IsSameKey(const RigElementKey& left, const RigElementKey& right) noexcept {
        return left.kind == right.kind && IsSameName(left.name, right.name);
    }

    static bool IsSameTransform(const Transform3d& left, const Transform3d& right) noexcept {
        return RigValuesMatch(RigValueType::Transform, &left, &right);
    }

    // NaN까지 비트로 견준다.
    static bool RigValuesMatch(RigValueType type, const void* left, const void* right) noexcept {
        double own[Numbers] = {};
        double other[Numbers] = {};
        const uint32 count = RigNodeProbe::ReadValue(type, left, own);
        (void)RigNodeProbe::ReadValue(type, right, other);
        return platform::MemoryEquals(own, other, count * sizeof(double));
    }

    bool IsSameValue(RigValueType type, const void* left, const void* right) noexcept {
        if (type == RigValueType::Name) {
            return IsSameName(*static_cast<const Name*>(left), *static_cast<const Name*>(right));
        }

        if (type == RigValueType::Element) {
            return IsSameKey(static_cast<const RigElementRef*>(left)->key,
                             static_cast<const RigElementRef*>(right)->key);
        }

        if (type != RigValueType::PoseItem) {
            return RigValuesMatch(type, left, right);
        }

        const auto& own = *static_cast<const RigPoseItem*>(left);
        const auto& other = *static_cast<const RigPoseItem*>(right);
        return IsSameKey(own.element.key, other.element.key) &&
               IsSameTransform(own.local, other.local) &&
               IsSameTransform(own.global, other.global) &&
               RigValuesMatch(RigValueType::Rotator, &own.angles, &other.angles) &&
               RigValuesMatch(RigValueType::Float, &own.curveValue, &other.curveValue) &&
               own.hasCurveValue == other.hasCurveValue;
    }

    bool HasSameOutputs() noexcept {
        for (uint32 index = 0; index < alone.outputs.Size(); ++index) {
            const RigValueSlot left = alone.Output(index);
            const RigValueSlot right = module.Output(index);
            if (!left.IsArray()) {
                if (!IsSameValue(left.Type(), left.Data(), right.Data())) {
                    return false;
                }

                continue;
            }

            const uint32 count = static_cast<uint32>(left.AsArray().Count());
            if (right.AsArray().Count() != count) {
                return false;
            }

            for (uint32 item = 0; item < count; ++item) {
                if (!IsSameValue(left.Type(), left.Item(item), right.Item(item))) {
                    return false;
                }
            }
        }

        return true;
    }

    bool IsSameElement(uint32 left, uint32 right) noexcept {
        const RigHierarchy& own = alone.hierarchy;
        const RigHierarchy& other = module.hierarchy;
        const Kind kind = own.Kind(left);
        if (kind == Kind::Curve) {
            const double values[] = {own.CurveValue(left), other.CurveValue(right)};
            return own.HasCurveValue(left) == other.HasCurveValue(right) &&
                   RigValuesMatch(RigValueType::Float, &values[0], &values[1]);
        }

        if (own.ParentCount(left) != other.ParentCount(right) ||
            own.IsChannel(left) != other.IsChannel(right)) {
            return false;
        }

        for (uint32 index = 0; index < own.ParentCount(left); ++index) {
            const RigParentWeight weight = own.ParentWeight(left, index, RigPoseKind::Current);
            const RigParentWeight otherWeight =
                other.ParentWeight(right, index, RigPoseKind::Current);
            if (!IsSameKey(own.Key(own.Parent(left, index)),
                           other.Key(other.Parent(right, index))) ||
                !platform::MemoryEquals(&weight, &otherWeight, sizeof(weight))) {
                return false;
            }
        }

        if (kind == Kind::Control) {
            const RigControlValue value = own.ControlValue(left);
            const RigControlValue otherValue = other.ControlValue(right);
            if (!platform::MemoryEquals(value.numbers, otherValue.numbers, sizeof(value.numbers))) {
                return false;
            }
        }

        for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
            for (const RigSpace space : {RigSpace::Local, RigSpace::Global}) {
                if (!own.IsChannel(left) && !IsSameTransform(own.Transform(left, space, pose),
                                                             other.Transform(right, space, pose))) {
                    return false;
                }
            }
        }

        return true;
    }

    // 요소의 차례까지 같고, 다른 모듈의 것은 처음 그대로다.
    bool HasSameHierarchy() noexcept {
        const RigHierarchy& other = module.hierarchy;
        uint32 left = 0;
        for (uint32 right = 0; right < other.ElementCount(); ++right) {
            if (module.IsDecoy(right)) {
                const Name name = other.ModuleName(other.ModuleOf(right));
                if (name != module.Text("decoy")) {
                    return false;
                }

                continue;
            }

            if (left == alone.hierarchy.ElementCount() ||
                !IsSameKey(alone.hierarchy.Key(left), other.Key(right)) ||
                !IsSameElement(left, right)) {
                return false;
            }

            ++left;
        }

        return left == alone.hierarchy.ElementCount();
    }

    bool HasStillDecoys() noexcept {
        const RigHierarchy& other = module.hierarchy;
        for (uint32 element = 1; element < module.decoyEnd; ++element) {
            const Kind kind = other.Kind(element);
            if (kind == Kind::Curve) {
                if (other.CurveValue(element) != 0.5) {
                    return false;
                }
            } else if (!other.IsChannel(element) &&
                       !IsSameTransform(
                           other.Transform(element, RigSpace::Global, RigPoseKind::Current),
                           other.Transform(element, RigSpace::Global, RigPoseKind::Initial))) {
                return false;
            }
        }

        return true;
    }

    // 다르면 다른 것의 이름을 돌려준다. 같으면 nullptr이다.
    const char* Run() noexcept {
        const RigExecuteResult left = alone.Run();
        const RigExecuteResult right = module.Run();
        if (left.isComplete != right.isComplete || left.failureCount != right.failureCount) {
            return "result";
        }

        if (left.failureCount != 0 &&
            (left.firstFailure.error != right.firstFailure.error ||
             !IsSameKey(left.firstFailure.element, right.firstFailure.element))) {
            return "failure";
        }

        didWork = didWork || left.failureCount == 0;
        if (!HasSameOutputs()) {
            return "outputs";
        }

        if (!HasSameHierarchy()) {
            return "hierarchy";
        }

        return HasStillDecoys() ? nullptr : "other module";
    }

    static constexpr uint32 Numbers = 16;

    Scene alone;
    Scene module;
    RandomStream random;
    RigNodePinList pins;
    Span<const Written> items = Items;
    bool didWork = false;
};

// 노드 하나를 타입 하나로 돌린다. 값은 오류 없이 돈 적이 있는지다.
bool CheckNode(const RigNodeType& node, RigValueType type, RigEvent event) noexcept {
    bool didWork = false;
    // 난수가 맞는 입력을 주지 않아 오류만 났으면 더 해 본다.
    for (uint64 seed = 1; seed <= (didWork ? 4 : 64); ++seed) {
        ParityPair pair(node, type, event, seed * 7919);
        for (uint32 round = 0; round < 8; ++round) {
            pair.GiveInputs(type);
            const char* const problem = pair.Run();
            CHECK(problem == nullptr);
            if (problem != nullptr) {
                fprintf(stderr, "  %.*s, type %u, event %u, seed %u, round %u: %s\n",
                        static_cast<int>(node.key.ByteCount()), node.key.Data(),
                        static_cast<uint32>(type), static_cast<uint32>(event),
                        static_cast<uint32>(seed), round, problem);
                return true;
            }
        }

        didWork = didWork || pair.didWork;
    }

    return didWork;
}

TEST(RigNodeParity_EveryNodeRunsTheSameInAModule) {
    uint32 count = 0;
    uint32 working = 0;
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        if (DiffersInModules(node.type.key)) {
            continue;
        }

        const RigValueType fixed[] = {RigValueType::Float};
        const Span<const RigValueType> types =
            node.type.anyTypes.IsEmpty() ? Span<const RigValueType>(fixed) : node.type.anyTypes;
        bool didWork = false;
        for (const RigValueType type : types) {
            for (const RigEvent event : {RigEvent::Forward, RigEvent::Construction}) {
                didWork = CheckNode(node.type, type, event) || didWork;
            }
        }

        ++count;
        working += didWork ? 1 : 0;
        if (!didWork) {
            fprintf(stderr, "  never succeeds: %.*s\n", static_cast<int>(node.type.key.ByteCount()),
                    node.type.key.Data());
        }
    }

    // 늘 오류만 나면 견준 것이 아니다. Connect에서만 도는 노드 셋은 여기서 돌지 않는다.
    CHECK(count > 200 && working >= count - 3);
}

} // namespace rig_node_parity_tests_file
