#include "RigModuleListScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

// 조립 rig의 모듈 목록을 읽고 검사하는 시험이다(Docs/Design/ControlRig 18.5·18.6절).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace control_rig_module_list_tests_file {
using Kind = ControlRigModuleProblem::Kind;

namespace {

constexpr uint32 NoModule = RigHierarchy::NoModule;

// 읽은 차례대로의 이름이 expected와 같다.
bool HasOrder(RigModuleListScene& scene, std::initializer_list<StringView> expected) noexcept {
    if (scene.data.Size() != expected.size()) {
        return false;
    }

    uint32 index = 0;
    for (const StringView name : expected) {
        if (scene.data[index++].name != scene.Text(name)) {
            return false;
        }
    }

    return true;
}

// 부모가 앞이고 자식은 목록의 차례다. 짧게 적은 재귀라 구현과 견줄 수 있다.
void AppendTree(Span<const uint32> parents, uint32 parent, Array<uint32>& out) noexcept {
    for (uint32 entry = 0; entry < parents.Size(); ++entry) {
        if (parents[entry] == parent) {
            CHECK(out.TryPushBack(uint32(entry)));
            AppendTree(parents, entry, out);
        }
    }
}

} // namespace

TEST(ControlRigModuleList_ReadsWhatAModuleNeeds) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 left = scene.AddLimb("leg_l");
    (void)scene.AddLimb("leg_r");
    scene.Give(left, "steps", RigValueType::Int, 3.0);
    scene.Bind(left, "speed", "", "pace");
    REQUIRE(scene.Read() == ErrorCode::None);
    CHECK(scene.problems.IsEmpty());
    REQUIRE(scene.data.Size() == 2);
    const ControlRigModuleData& first = scene.data[0];
    const ControlRigModuleData& second = scene.data[1];
    CHECK(first.name == scene.Text("leg_l") && first.parent == NoModule && first.entry == left);
    // 같은 rig를 쓰는 모듈은 자료 하나를 나눠 쓴다.
    REQUIRE(first.rig && first.rig.Get() == second.rig.Get());
    CHECK(first.rig->asset == scene.Of(scene.limb).Id() && !first.rig->program);
    CHECK(first.rig->connectors.Size() == 4);

    // 가져온 본은 빠진다.
    REQUIRE(first.rig->elements.Size() == 2 && first.elementNames.Size() == 2);
    CHECK(first.rig->elements[0].name == scene.Text("hip"));
    CHECK(first.rig->elements[0].tags.Size() == 1 && first.rig->elements[0].parents.Size() == 1);
    CHECK(first.rig->controls.Size() == 1 && first.rig->controls[0].value.Size() == 1);
    CHECK(first.elementNames[0] == scene.Text("leg_l/hip"));
    CHECK(first.elementNames[1] == scene.Text("leg_l/foot"));
    CHECK(second.elementNames[0] == scene.Text("leg_r/hip"));

    // 변수는 조립 rig의 것 다음부터 센다.
    REQUIRE(first.variableNames.Size() == 4);
    CHECK(first.variableNames[1] == scene.Text("leg_l/steps"));
    CHECK(first.firstVariable == 1 && second.firstVariable == 5);
    REQUIRE(first.values.Size() == 1);
    CHECK(first.values[0].variable == 1 && first.values[0].value.Values<int32>()[0] == 3);
    REQUIRE(first.bindings.Size() == 1);
    CHECK(first.bindings[0].variable == 0 && first.bindings[0].sourceModule == NoModule &&
          first.bindings[0].sourceVariable == 0);
    CHECK(first.connections.Targets(scene.Text("base")).Size() == 1);
    CHECK(first.connections.Targets(scene.Text("aim")).IsEmpty());
}

// 선택 커넥터를 잇지 않으면 넣지 않을 요소다. 부모를 거쳐 닿으면 모두 딸린 것이다.
TEST(ControlRigModuleList_FindsWhatFollowsOptionalConnectors) {
    RandomStream random(0x10d);
    constexpr uint32 OptionalCount = 3;
    for (uint32 round = 0; round < 20; ++round) {
        RigModuleListScene scene;
        REQUIRE(scene.ready);
        ControlRig& limb = scene.Of(scene.limb);
        limb.elements.Clear();
        limb.controls.Clear();
        const uint32 firstOptional = static_cast<uint32>(limb.connectors.Size());
        for (uint32 index = 0; index < OptionalCount; ++index) {
            scene
                .AddConnector(scene.limb,
                              scene.names.Acquire(scene.Numbered("o", index)).Value().View())
                .isOptional = true;
        }

        // 요소마다 앞의 요소와 커넥터를 섞어 부모로 삼고, 닿는 커넥터를 비트로 적어 둔다.
        const uint32 count = 1 + random.NextUInt32Below(20);
        Array<uint32> reached(scene.allocator);
        for (uint32 element = 0; element < count; ++element) {
            ControlRigElement added(scene.allocator);
            added.kind = RigElementKind::Pivot;
            added.name = scene.Numbered("e", element);
            uint32 bits = 0;
            const uint32 places = element + OptionalCount;
            const uint32 step = 1 + random.NextUInt32Below(5);
            uint32 parents = random.NextUInt32Below(4);
            for (uint32 place = random.NextUInt32Below(step); place < places && parents > 0;
                 place += step, --parents) {
                ControlRigParent parent;
                const bool isElement = place < element;
                parent.kind = isElement ? RigElementKind::Pivot : RigElementKind::Connector;
                parent.name =
                    isElement ? scene.Numbered("e", place) : scene.Numbered("o", place - element);
                CHECK(added.parents.TryPushBack(parent));
                bits |= isElement ? reached[place] : 1u << (place - element);
            }

            CHECK(limb.elements.TryPushBack(Move(added)));
            CHECK(reached.TryPushBack(uint32(bits)));
        }

        (void)scene.AddLimb("leg");
        REQUIRE(scene.Read() == ErrorCode::None);
        Array<uint32> found(scene.allocator);
        CHECK(found.TryResize(count));
        for (uint32& bits : found) {
            bits = 0;
        }

        for (const ControlRigModuleRig::Dependent& dependent : scene.data[0].rig->dependents) {
            REQUIRE(dependent.element < count && dependent.connector >= firstOptional &&
                    dependent.connector < firstOptional + OptionalCount);
            const uint32 bit = 1u << (dependent.connector - firstOptional);
            // 한 번만 적는다.
            CHECK((found[dependent.element] & bit) == 0);
            found[dependent.element] |= bit;
        }

        for (uint32 element = 0; element < count; ++element) {
            CHECK(found[element] == reached[element]);
        }
    }
}

TEST(ControlRigModuleList_ParentsRunFirst) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddLimb("hand", "arm");
    (void)scene.AddLimb("tail");
    (void)scene.AddLimb("spine");
    (void)scene.AddLimb("arm", "spine");
    (void)scene.AddLimb("head", "spine");
    REQUIRE(scene.Read() == ErrorCode::None);
    CHECK(HasOrder(scene, {"tail", "spine", "arm", "hand", "head"}));
    CHECK(scene.data[2].parent == 1 && scene.data[3].parent == 2 && scene.data[4].parent == 1);
    CHECK(scene.data[3].entry == 0);
}

TEST(ControlRigModuleList_RandomTreesKeepTheListOrder) {
    RandomStream random(0x10c);
    for (uint32 round = 0; round < 12; ++round) {
        RigModuleListScene scene;
        REQUIRE(scene.ready);
        const uint32 count = 1 + random.NextUInt32Below(24);
        // 번호를 섞은 나무다. ranks가 작은 것만 부모가 된다.
        Array<uint32> ranks(scene.allocator);
        Array<uint32> parents(scene.allocator);
        for (uint32 entry = 0; entry < count; ++entry) {
            CHECK(ranks.TryInsert(random.NextUInt32Below(entry + 1), entry));
        }

        for (uint32 entry = 0; entry < count; ++entry) {
            const uint32 other = random.NextUInt32Below(count);
            CHECK(parents.TryPushBack(ranks[other] < ranks[entry] ? uint32(other)
                                                                  : uint32(NoModule)));
        }

        for (uint32 entry = 0; entry < count; ++entry) {
            const Name parent =
                parents[entry] != NoModule ? scene.Numbered("m", parents[entry]) : Name();
            CHECK(scene.AddLimb("temporary") == entry);
            scene.Module(entry).name = scene.Numbered("m", entry);
            scene.Module(entry).parent = parent;
        }

        Array<uint32> expected(scene.allocator);
        AppendTree(parents.View(), NoModule, expected);
        REQUIRE(scene.Read() == ErrorCode::None);
        REQUIRE(scene.data.Size() == count && expected.Size() == count);
        for (uint32 module = 0; module < count; ++module) {
            const ControlRigModuleData& data = scene.data[module];
            CHECK(data.entry == expected[module]);
            const uint32 parent = parents[data.entry];
            CHECK(parent == NoModule
                      ? data.parent == NoModule
                      : data.parent < module && scene.data[data.parent].entry == parent);
        }
    }
}

TEST(ControlRigModuleList_ReportsModules) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddLimb("leg");
    ControlRigModuleEntry& module = scene.Module(leg);
    module.name = Name();
    CHECK(scene.HasOnly(Kind::InvalidName, leg));
    module.name = scene.Text("a/b");
    CHECK(scene.HasOnly(Kind::InvalidName, leg, "a/b"));
    module.name = scene.Text("leg");
    module.parent = scene.Text("hip");
    CHECK(scene.HasOnly(Kind::UnknownParent, leg, "hip"));
    module.parent = module.name;
    CHECK(scene.HasOnly(Kind::ParentCycle, leg, "leg"));
    module.parent = Name();
    const uint32 other = scene.AddLimb("LEG");
    CHECK(scene.HasOnly(Kind::RepeatedName, other, "LEG"));
    scene.Module(other).name = scene.Text("arm");
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());

    // 서로를 부모로 삼으면 한 번만 알려도 된다. 끊을 곳은 하나다.
    module.parent = scene.Text("arm");
    scene.Module(other).parent = scene.Text("leg");
    CHECK(scene.HasOnly(Kind::ParentCycle, leg, "leg"));
    scene.Module(other).parent = Name();

    (void)scene.AddConnector(scene.assembly, "base");
    scene.Of(scene.assembly).connectors[0].isPrimary = true;
    CHECK(scene.HasOnly(Kind::HasConnectors, ControlRigModuleProblem::None));
}

TEST(ControlRigModuleList_ReportsRigsThatAreNotModules) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    ObjectHandle other;
    REQUIRE(scene.Create(0x4d03, other));
    const uint32 module = scene.AddModule("leg", "", ObjectHandle());
    CHECK(scene.HasOnly(Kind::MissingRig, module));
    const auto use = [&](ObjectHandle rig) noexcept {
        return asset_test::WithBorrow<ControlRig>(
            scene.Registry(), scene.assembly, [&](ControlRig& target) noexcept {
                return scene.Registry()
                    .SetElementReference(scene.Registry().OwnerAccess(), scene.assembly,
                                         target.modules, module, target.modules[module].rig, rig)
                    .IsOk();
            });
    };
    REQUIRE(use(scene.assembly));
    CHECK(scene.HasOnly(Kind::SelfRig, module));
    REQUIRE(use(other));
    CHECK(scene.HasOnly(Kind::NotModuleRig, module));
    scene.FillLimb(other);
    CHECK(scene.Read() == ErrorCode::None);
    // 모듈 rig 자신의 잘못은 그 에셋을 컴파일할 때 자세히 알린다.
    scene.Of(other).elements[1].name = Name();
    CHECK(scene.HasOnly(Kind::BrokenRig, module));
}

TEST(ControlRigModuleList_ReportsNamesThatDoNotFit) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddLimb("leg");
    ControlRigElement taken(scene.allocator);
    taken.kind = RigElementKind::Pivot;
    taken.name = scene.Text("leg/hip");
    CHECK(scene.Of(scene.assembly).elements.TryPushBack(Move(taken)));
    CHECK(scene.HasOnly(Kind::TakenName, leg, "hip"));
    // 종류가 다르면 다른 요소다.
    scene.Of(scene.assembly).elements[1].kind = RigElementKind::Bone;
    CHECK(scene.Read() == ErrorCode::None);

    char letters[252];
    for (char& letter : letters) {
        letter = 'x';
    }

    // 앞에 leg/가 붙어 255바이트를 하나 넘는다.
    const StringView longName(letters, sizeof(letters));
    scene.Of(scene.limb).variables[3].name = scene.Text(longName);
    CHECK(scene.HasOnly(Kind::NameTooLong, leg, longName));
    scene.Of(scene.limb).variables[3].name = scene.Text(StringView(letters, sizeof(letters) - 1));
    CHECK(scene.Read() == ErrorCode::None);
}

TEST(ControlRigModuleList_TargetsComeFromModulesThatRanBefore) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 first = scene.AddLimb("first");
    const uint32 second = scene.AddLimb("second");
    scene.Connect(second, "aim", {"first/toe"});
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    for (const StringView target : {"first/hip", "second/hip"}) {
        scene.Connect(first, "aim", {target});
        CHECK(scene.HasOnly(Kind::LaterTarget, first, "aim", 1));
        CHECK(scene.Module(first).connections.TryRemoveAt(1));
    }

    // 만든 뒤에 이으면 어느 모듈의 것이든 된다.
    scene.Connect(first, "late", {"second/hip"});
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    // 없는 모듈의 이름은 메시의 본일 수 있다.
    scene.Connect(first, "fingers", {"third/hip", "root"});
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    CHECK(scene.data[0].connections.Targets(scene.Text("fingers")).Size() == 2);

    // 이름이 같은 본이 조립 rig에 있으면 그것이다.
    ControlRigElement bone(scene.allocator);
    bone.name = scene.Text("second/bone");
    bone.isFromSkeleton = true;
    CHECK(scene.Of(scene.assembly).elements.TryPushBack(Move(bone)));
    scene.Connect(first, "aim", {"second/bone"});
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
}

TEST(ControlRigModuleList_ReportsConnections) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddLimb("leg");
    scene.Connect(leg, "wing", {"root"});
    CHECK(scene.HasOnly(Kind::UnknownConnector, leg, "wing", 1));
    CHECK(scene.Module(leg).connections.TryRemoveAt(1));
    scene.Connect(leg, "base", {"root"});
    CHECK(scene.HasOnly(Kind::RepeatedConnection, leg, "base", 1));
    CHECK(scene.Module(leg).connections.TryRemoveAt(1));
    scene.Connect(leg, "aim", {"root", "root"});
    CHECK(scene.HasOnly(Kind::TooManyTargets, leg, "aim", 1));
    CHECK(scene.data[0].connections.Targets(scene.Text("aim")).IsEmpty());
    ControlRigModuleConnection& aim = scene.Module(leg).connections[1];
    CHECK(aim.targets.TryRemoveAt(1));
    aim.targets[0].kind = RigElementKind::Connector;
    CHECK(scene.HasOnly(Kind::InvalidTarget, leg, "aim", 1));
    aim.targets[0].kind = RigElementKind::Bone;
    aim.targets[0].name = Name();
    CHECK(scene.HasOnly(Kind::InvalidTarget, leg, "aim", 1));
    CHECK(scene.Module(leg).connections.TryRemoveAt(1));

    // 빈 항목은 끊은 것이다. 꼭 이어야 하는 커넥터만 알린다.
    CHECK(scene.Module(leg).connections[0].targets.TryRemoveAt(0));
    CHECK(scene.HasOnly(Kind::Unconnected, leg, "base"));
    CHECK(scene.Module(leg).connections.TryRemoveAt(0));
    CHECK(scene.HasOnly(Kind::Unconnected, leg, "base"));
}

TEST(ControlRigModuleList_ReportsValues) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddLimb("leg");
    scene.Give(leg, "speed", RigValueType::Float, 2.0);
    REQUIRE(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    ControlRigModuleValue& value = scene.Module(leg).values[0];
    value.variable = scene.Text("height");
    CHECK(scene.HasOnly(Kind::UnknownValue, leg, "height", 0));
    value.variable = scene.Text("secret");
    CHECK(scene.HasOnly(Kind::UnknownValue, leg, "secret", 0));
    // 정수를 실수에 저절로 넣지 않는다. 타입을 바꾼 것을 알려야 한다.
    value.variable = scene.Text("steps");
    CHECK(scene.HasOnly(Kind::WrongValue, leg, "steps", 0));
    value.variable = scene.Text("lengths");
    CHECK(scene.HasOnly(Kind::WrongValue, leg, "lengths", 0));
    value.isArray = true;
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    REQUIRE(scene.data[0].values.Size() == 1);
    CHECK(scene.data[0].values[0].value.Count() == 1);
    value.variable = scene.Text("speed");
    value.isArray = false;
    CHECK(value.value.numbers.TryPushBack(3.0));
    CHECK(scene.HasOnly(Kind::WrongValue, leg, "speed", 0));
    CHECK(value.value.numbers.TryRemoveAt(1));
    scene.Give(leg, "speed", RigValueType::Float, 5.0);
    CHECK(scene.HasOnly(Kind::RepeatedValue, leg, "speed", 1));
    CHECK(scene.data[0].values[0].value.Values<double>()[0] == 2.0);
}

TEST(ControlRigModuleList_ValuesKeepTheirEnumeration) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    scene.AddVariable(scene.limb, "space", RigValueType::Enum);
    ControlRigVariable& variable = scene.Of(scene.limb).variables[4];
    variable.enumType = scene.Text("rocks::RigSpace");
    scene.AddVariable(scene.assembly, "mode", RigValueType::Enum);
    ControlRigVariable& mode = scene.Of(scene.assembly).variables[1];
    mode.enumType = scene.Text("rocks::RigAxis");
    const uint32 leg = scene.AddLimb("leg");
    scene.Give(leg, "space", RigValueType::Enum, 1.0);
    scene.Module(leg).values[0].enumType = scene.Text("rocks::RigAxis");
    CHECK(scene.HasOnly(Kind::WrongValue, leg, "space", 0));
    scene.Module(leg).values[0].enumType = variable.enumType;
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    scene.Bind(leg, "space", "", "mode");
    CHECK(scene.HasOnly(Kind::WrongBinding, leg, "space", 0));
    mode.enumType = variable.enumType;
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
}

TEST(ControlRigModuleList_ReportsBindings) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 first = scene.AddLimb("first");
    const uint32 second = scene.AddLimb("second");
    scene.Bind(second, "speed", "first", "steps");
    REQUIRE(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    REQUIRE(scene.data[1].bindings.Size() == 1);
    CHECK(scene.data[1].bindings[0].sourceModule == 0 &&
          scene.data[1].bindings[0].sourceVariable == 1);

    ControlRigModuleBinding& binding = scene.Module(second).bindings[0];
    const auto set = [&](StringView variable, StringView module, StringView source) noexcept {
        binding.variable = scene.Text(variable);
        binding.sourceModule = module.IsEmpty() ? Name() : scene.Text(module);
        binding.sourceVariable = scene.Text(source);
    };
    set("height", "first", "speed");
    CHECK(scene.HasOnly(Kind::UnknownBinding, second, "height", 0));
    set("secret", "first", "speed");
    CHECK(scene.HasOnly(Kind::UnknownBinding, second, "secret", 0));
    set("speed", "third", "speed");
    CHECK(scene.HasOnly(Kind::UnknownSource, second, "third", 0));
    set("speed", "first", "height");
    CHECK(scene.HasOnly(Kind::UnknownSource, second, "height", 0));
    set("speed", "first", "secret");
    CHECK(scene.HasOnly(Kind::UnknownSource, second, "secret", 0));
    set("speed", "", "height");
    CHECK(scene.HasOnly(Kind::UnknownSource, second, "height", 0));
    // 실수는 정수가 되지 않고, 배열은 배열에서만 받는다.
    set("steps", "first", "speed");
    CHECK(scene.HasOnly(Kind::WrongBinding, second, "steps", 0));
    set("lengths", "first", "speed");
    CHECK(scene.HasOnly(Kind::WrongBinding, second, "lengths", 0));
    set("lengths", "first", "lengths");
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());
    scene.Bind(second, "lengths", "first", "lengths");
    CHECK(scene.HasOnly(Kind::RepeatedBinding, second, "lengths", 1));
    CHECK(scene.Module(second).bindings.TryRemoveAt(1));

    // 조립 rig 자신의 변수는 공개가 아니어도 된다.
    scene.Of(scene.assembly).variables[0].isPublic = false;
    set("speed", "", "pace");
    CHECK(scene.Read() == ErrorCode::None && scene.problems.IsEmpty());

    scene.Bind(first, "speed", "second", "steps");
    CHECK(scene.HasOnly(Kind::LaterSource, first, "steps", 0));
    CHECK(scene.data[0].bindings.Size() == 1);
}

TEST(ControlRigModuleList_ReportsBindingCycles) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 a = scene.AddLimb("a");
    const uint32 b = scene.AddLimb("b");
    const uint32 c = scene.AddLimb("c");
    // d는 돌고 있는 b에서 받을 뿐 돌지 않는다.
    const uint32 d = scene.AddLimb("d");
    scene.Bind(a, "speed", "c", "speed");
    scene.Bind(b, "speed", "a", "speed");
    scene.Bind(c, "speed", "b", "speed");
    scene.Bind(d, "speed", "b", "speed");
    CHECK(scene.Read() == ErrorCode::InvalidArgument && scene.data.IsEmpty());
    REQUIRE(scene.problems.Size() == 4);
    CHECK(scene.problems[0].kind == Kind::LaterSource && scene.problems[0].module == a);
    const uint32 expected[] = {a, b, c};
    for (uint32 index = 0; index < 3; ++index) {
        const ControlRigModuleProblem& problem = scene.problems[index + 1];
        CHECK(problem.kind == Kind::BindingCycle && problem.module == expected[index] &&
              problem.item == 0 && problem.name == scene.Text("speed"));
    }

    // 쓰지 못한 항목이 앞에 있어도 번호는 에셋의 것이다.
    ControlRigModuleBinding unknown;
    unknown.variable = scene.Text("speed");
    unknown.sourceModule = scene.Text("a");
    unknown.sourceVariable = scene.Text("nothing");
    CHECK(scene.Module(b).bindings.TryInsert(ControlRigModuleBinding(unknown), 0));
    CHECK(scene.Read() == ErrorCode::InvalidArgument && scene.problems.Size() == 5);
    CHECK(scene.problems[1].kind == Kind::UnknownSource && scene.problems[1].item == 0);
    CHECK(scene.problems[3].kind == Kind::BindingCycle && scene.problems[3].module == b &&
          scene.problems[3].item == 1);
    CHECK(scene.Module(b).bindings.TryRemoveAt(0));

    // 다른 변수를 거치면 돌지 않는다.
    scene.Module(a).bindings[0].sourceVariable = scene.Text("steps");
    CHECK(scene.HasOnly(Kind::LaterSource, a, "steps", 0));
}

TEST(ControlRigModuleList_AllocationFailuresAreReported) {
    RigModuleListScene scene;
    REQUIRE(scene.ready);
    const uint32 first = scene.AddLimb("first");
    const uint32 second = scene.AddLimb("second", "first");
    scene.Give(first, "steps", RigValueType::Int, 3.0);
    scene.Bind(second, "speed", "first", "steps");
    scene.Connect(second, "fingers", {"first/hip", "root"});
    NFailAllocator failing(scene.allocator);
    failing.DisableFailure();
    {
        Array<ControlRigModuleData> out(failing);
        REQUIRE(scene.Read(out) == ErrorCode::None && out.Size() == 2);
    }

    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 20);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        Array<ControlRigModuleData> out(failing);
        const ErrorCode error = scene.Read(out);
        REQUIRE(error == ErrorCode::None ? out.Size() == 2
                                         : error == ErrorCode::OutOfMemory && out.IsEmpty());
        failing.DisableFailure();
    }
}

} // namespace control_rig_module_list_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
