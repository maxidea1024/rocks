#pragma once

#include "RigTestHierarchy.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigModule.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigModules.h>
#include <Object/ObjectRegistry.h>

namespace rocks::rig_test {

#if ROCKS_WITH_EDITOR_DATA

// 조립 rig 하나와 그것에 끼울 모듈 rig limb다. limb에는 이런 것이 있다.
//   커넥터: base(기본), aim(선택), fingers(선택, 여럿), late(선택, 만든 뒤)
//   요소: 가져온 본 thigh, base를 따르는 피벗 hip, 컨트롤 foot
//   변수: speed(Float), steps(Int), lengths(Float[]), secret(Float, 비공개)
// 조립 rig에는 본 root와 변수 pace(Float)가 있다.
struct RigModuleListScene : RigScene {
    RigModuleListScene() noexcept
        : env(&names), problems(allocator), data(allocator), hierarchy(allocator) {
        ready = env.Ready() && RegisterControlRigTypes(env.modules).IsOk() &&
                Create(0x4d01, assembly) && Create(0x4d02, limb);
        if (!ready) {
            return;
        }

        ControlRigElement root(allocator);
        root.name = Text("root");
        CHECK(Of(assembly).elements.TryPushBack(Move(root)));
        AddVariable(assembly, "pace", RigValueType::Float);
        FillLimb(limb);
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool Create(uint64 id, ObjectHandle& out) noexcept {
        ConstructionContext transaction(Registry(), Registry().OwnerAccess());
        auto package = NewPackage(transaction, asset_test::FixedId(id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        auto made =
            NewRepresentativeAsset(transaction, package.Value(), GeneratedType<ControlRig>::Id());
        auto root = made ? transaction.Commit()
                         : Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
        if (!root) {
            return false;
        }

        out = made.Value();
        return roots.TryPushBack(Move(root.Value())).IsOk();
    }

    ControlRig& Of(ObjectHandle rig) noexcept {
        ControlRig* const found = asset_test::Pointer<ControlRig>(Registry(), rig);
        ROCKS_ASSERT(found != nullptr);
        return *found;
    }

    void AddVariable(ObjectHandle rig, StringView name, RigValueType type, bool isArray = false,
                     bool isPublic = true) noexcept {
        ControlRigVariable variable(allocator);
        variable.name = Text(name);
        variable.type = type;
        variable.isArray = isArray;
        variable.isPublic = isPublic;
        CHECK(Of(rig).variables.TryPushBack(Move(variable)));
    }

    ControlRigConnector& AddConnector(ObjectHandle rig, StringView name) noexcept {
        Array<ControlRigConnector>& connectors = Of(rig).connectors;
        ControlRigConnector connector(allocator);
        connector.name = Text(name);
        CHECK(connectors.TryPushBack(Move(connector)));
        return connectors[connectors.Size() - 1];
    }

    void FillLimb(ObjectHandle rig) noexcept {
        AddConnector(rig, "base").isPrimary = true;
        AddConnector(rig, "aim").isOptional = true;
        ControlRigConnector& fingers = AddConnector(rig, "fingers");
        fingers.isOptional = true;
        fingers.isArray = true;
        ControlRigConnector& late = AddConnector(rig, "late");
        late.isOptional = true;
        late.isAfterConstruction = true;

        ControlRig& target = Of(rig);
        ControlRigElement thigh(allocator);
        thigh.name = Text("thigh");
        thigh.isFromSkeleton = true;
        CHECK(target.elements.TryPushBack(Move(thigh)));
        ControlRigElement hip(allocator);
        hip.kind = RigElementKind::Pivot;
        hip.name = Text("hip");
        ControlRigParent parent;
        parent.kind = RigElementKind::Connector;
        parent.name = Text("base");
        CHECK(hip.parents.TryPushBack(parent));
        CHECK(hip.tags.TryPushBack(Text("Leg")));
        CHECK(target.elements.TryPushBack(Move(hip)));
        ControlRigElement foot(allocator);
        foot.kind = RigElementKind::Control;
        foot.name = Text("foot");
        CHECK(target.elements.TryPushBack(Move(foot)));
        ControlRigControl control(allocator);
        control.name = Text("foot");
        control.type = RigControlType::Float;
        CHECK(control.value.TryPushBack(2.0));
        CHECK(target.controls.TryPushBack(Move(control)));

        AddVariable(rig, "speed", RigValueType::Float);
        AddVariable(rig, "steps", RigValueType::Int);
        AddVariable(rig, "lengths", RigValueType::Float, true);
        AddVariable(rig, "secret", RigValueType::Float, false, false);
    }

    // 조립 rig에 모듈을 더하고 기본 커넥터를 root에 잇는다. 돌려준 것은 목록의 번호다.
    uint32 AddModule(StringView name, StringView parent, ObjectHandle rig) noexcept {
        uint32 entry = 0;
        const bool isAdded = asset_test::WithBorrow<ControlRig>(
            Registry(), assembly, [&](ControlRig& target) noexcept {
                auto added =
                    Registry().AddElement(Registry().OwnerAccess(), assembly, target.modules);
                if (!added) {
                    return false;
                }

                entry = static_cast<uint32>(added.Value());
                ControlRigModuleEntry& module = target.modules[entry];
                module.name = Text(name);
                module.parent = parent.IsEmpty() ? Name() : Text(parent);
                return Registry()
                    .SetElementReference(Registry().OwnerAccess(), assembly, target.modules, entry,
                                         module.rig, rig)
                    .IsOk();
            });
        CHECK(isAdded);
        Connect(entry, "base", {"root"});
        return entry;
    }

    uint32 AddLimb(StringView name, StringView parent = {}) noexcept {
        return AddModule(name, parent, limb);
    }

    ControlRigModuleEntry& Module(uint32 entry) noexcept {
        return Of(assembly).modules[entry];
    }

    // 본에 잇는다.
    void Connect(uint32 entry, StringView connector,
                 std::initializer_list<StringView> targets) noexcept {
        ControlRigModuleConnection connection(allocator);
        connection.connector = Text(connector);
        for (const StringView name : targets) {
            ControlRigTarget target;
            target.kind = RigElementKind::Bone;
            target.name = Text(name);
            CHECK(connection.targets.TryPushBack(target));
        }

        CHECK(Module(entry).connections.TryPushBack(Move(connection)));
    }

    void Bind(uint32 entry, StringView variable, StringView module, StringView source) noexcept {
        ControlRigModuleBinding binding;
        binding.variable = Text(variable);
        binding.sourceModule = module.IsEmpty() ? Name() : Text(module);
        binding.sourceVariable = Text(source);
        CHECK(Module(entry).bindings.TryPushBack(binding));
    }

    void Give(uint32 entry, StringView variable, RigValueType type, double value,
              bool isArray = false) noexcept {
        ControlRigModuleValue added(allocator);
        added.variable = Text(variable);
        added.type = type;
        added.isArray = isArray;
        CHECK(added.value.numbers.TryPushBack(value));
        CHECK(Module(entry).values.TryPushBack(Move(added)));
    }

    // 편집기의 검사처럼 모듈 rig의 변수 목록을 본다.
    ErrorCode Read() noexcept {
        return Read(data);
    }

    ErrorCode Read(Array<ControlRigModuleData>& out) noexcept {
        Allocator& used = out.GetAllocator();
        ControlRig& rig = Of(assembly);
        ControlRigModuleRigs opened(used);
        if (auto done = opened.Open(Registry(), Registry().OwnerAccess(), rig); !done) {
            return done.Error();
        }

        CHECK(BuildRigHierarchy(rig, hierarchy));
        Array<ControlRigModuleRig::Variable> variables(allocator);
        for (const ControlRigVariable& variable : rig.variables) {
            CHECK(variables.TryPushBack(
                ControlRigModuleRig::Variable{variable.name, variable.type, variable.isArray,
                                              variable.isPublic, variable.enumType}));
        }

        return ReadControlRigModules({rig, opened, hierarchy, variables.View(), names}, out,
                                     problems)
            .Error();
    }

    // 잘못이 이것 하나뿐이다. 오류면 자료가 비어 있고 경고면 읽었다.
    bool HasOnly(ControlRigModuleProblem::Kind kind, uint32 entry, StringView name = {},
                 uint32 item = ControlRigModuleProblem::None) noexcept {
        const ControlRigModuleProblem expected{kind, entry, item,
                                               name.IsEmpty() ? Name() : Text(name)};
        const ErrorCode error = Read();
        return error == (expected.IsError() ? ErrorCode::InvalidArgument : ErrorCode::None) &&
               data.IsEmpty() == expected.IsError() && problems.Size() == 1 &&
               problems[0] == expected;
    }

    asset_test::AssetEnv env;
    Array<RootRef<Object>> roots{allocator};
    ObjectHandle assembly;
    ObjectHandle limb;
    Array<ControlRigModuleProblem> problems;
    Array<ControlRigModuleData> data;
    RigHierarchy hierarchy;
    bool ready = false;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::rig_test
