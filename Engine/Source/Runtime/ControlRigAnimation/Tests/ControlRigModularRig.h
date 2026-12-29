#pragma once

#include "../../ControlRig/Tests/RigTestProgram.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/ControlRigModuleData.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::rig_test {

// 모듈 rig 하나를 여러 이름으로 끼운 조립 rig의 자료를 손으로 만든다. 모듈에는 컨트롤 dial(Float)이
// 있고, 변수와 이벤트는 limb의 것이다. 커넥터는 없다.
//
//   ModularRig modular(scene.allocator, scene.names, scene.nodes);
//   (void)modular.own.Variable(scene.Text("pace"), modular.own.Number(1.0), true);
//   (void)modular.limb.Variable(scene.Text("speed"), modular.limb.Number(1.0), true);
//   scene.data = modular.Make(scene.hierarchy, {"arm_l", "arm_r"});
struct ModularRig {
    ModularRig(Allocator& memory, NamePool& pool, const RigNodeRegistry& registry) noexcept
        : allocator(memory), names(pool), nodes(registry), own(memory), limb(memory),
          bindings(memory) {
    }

    Name Text(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    // step을 주어 Test.Action을 부르는 모듈의 이벤트다.
    void On(RigEvent event, int32 step, Name name = Name()) noexcept {
        limb.Event(event, name);
        (void)limb.Call("Test.Action", limb.Constant(RigValueType::Int, step));
        (void)limb.Emit(RigOpcode::End);
    }

    SharedPtr<const RigProgram> Link(RigTestTables& tables) noexcept {
        auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
        CHECK(program && program.Value()->Link(tables.View(), nodes, names));
        return SharedPtr<const RigProgram>(Move(program.Value()));
    }

    SharedPtr<const ControlRigModuleRig> MakeLimb() noexcept {
        auto made = SharedPtr<ControlRigModuleRig>::TryMake(allocator, allocator);
        CHECK(made);
        ControlRigModuleRig& out = *made.Value();
        out.program = Link(limb);
        for (const RigProgram::Variable& variable : out.program->Variables()) {
            CHECK(out.variables.TryPushBack(ControlRigModuleRig::Variable{
                variable.name, variable.type, variable.isArray, variable.isPublic, Name()}));
        }

        ControlRigElement dial(allocator);
        dial.kind = RigElementKind::Control;
        dial.name = Text("dial");
        CHECK(out.elements.TryPushBack(Move(dial)));
        ControlRigControl control(allocator);
        control.name = Text("dial");
        control.type = RigControlType::Float;
        CHECK(control.value.TryPushBack(0.0));
        CHECK(out.controls.TryPushBack(Move(control)));
        return SharedPtr<const ControlRigModuleRig>(Move(made.Value()));
    }

    // base는 바탕의 계층이다. bindings는 첫 모듈의 것이다.
    SharedPtr<const ControlRigData> Make(const RigHierarchy& base,
                                         std::initializer_list<StringView> modules) noexcept {
        auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
        CHECK(made);
        ControlRigData& out = *made.Value();
        CHECK(out.hierarchy.CopyFrom(base));
        out.program = Link(own);
        const SharedPtr<const ControlRigModuleRig> rig = MakeLimb();
        RigHierarchyBuilder adder(out.hierarchy);
        uint32 firstVariable = static_cast<uint32>(out.program->Variables().Size());
        for (const StringView name : modules) {
            ControlRigModuleData module(allocator);
            module.name = Text(name);
            module.entry = static_cast<uint32>(out.modules.Size());
            module.rig = rig;
            CHECK(module.elementNames.TryPushBack(Full(name, Text("dial"))));
            for (const ControlRigModuleRig::Variable& variable : rig->variables) {
                CHECK(module.variableNames.TryPushBack(Full(name, variable.name)));
            }

            module.firstVariable = firstVariable;
            firstVariable += static_cast<uint32>(rig->variables.Size());
            if (out.modules.IsEmpty()) {
                CHECK(module.bindings.TryAppend(bindings.View()));
            }

            CHECK(adder.AddModule(module.name, RigHierarchy::NoModule));
            CHECK(out.modules.TryPushBack(Move(module)));
        }

        return SharedPtr<const ControlRigData>(Move(made.Value()));
    }

    Name Full(StringView module, Name name) noexcept {
        const auto lease = names.Acquire(name);
        StringBuilder<> text(allocator);
        CHECK(lease && text.TryAppendFormat("{}/{}", module, lease.Value().View()));
        return Text(text.View());
    }

    Allocator& allocator;
    NamePool& names;
    const RigNodeRegistry& nodes;
    RigTestTables own;
    RigTestTables limb;
    Array<ControlRigModuleData::Binding> bindings;
};

} // namespace rocks::rig_test
