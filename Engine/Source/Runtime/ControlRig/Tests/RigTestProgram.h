#pragma once

#include "RigTestHierarchy.h"
#include "RigTestNodes.h"

#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramRunner.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::rig_test {

// 손으로 적는 프로그램의 표다. 컴파일러가 없을 때 시험이 쓴다.
struct RigTestTables {
    explicit RigTestTables(Allocator& allocator) noexcept
        : instructions(allocator), operands(allocator), constants(allocator), numbers(allocator),
          names(allocator), works(allocator), variables(allocator), nodes(allocator),
          copies(allocator), jumps(allocator), loops(allocator), events(allocator) {
    }

    RigProgramTables View() const noexcept {
        RigProgramTables tables;
        tables.instructions = instructions.View();
        tables.operands = operands.View();
        tables.constants = constants.View();
        tables.numbers = numbers.View();
        tables.names = names.View();
        tables.works = works.View();
        tables.variables = variables.View();
        tables.nodes = nodes.View();
        tables.copies = copies.View();
        tables.jumps = jumps.View();
        tables.loops = loops.View();
        tables.events = events.View();
        return tables;
    }

    // 예: Constant(RigValueType::Vec3, 1.0, 2.0, 3.0)
    template <typename... Numbers>
    RigOperand Constant(RigValueType type, Numbers... values) noexcept {
        const double list[] = {static_cast<double>(values)...};
        return AddConstant(type, false, 1, list);
    }

    RigOperand Number(double value) noexcept {
        return Constant(RigValueType::Float, value);
    }

    RigOperand NameConstant(Name name) noexcept {
        return Constant(RigValueType::Name, Text(name));
    }

    RigOperand Element(RigElementKind kind, Name name) noexcept {
        return Constant(RigValueType::Element, static_cast<double>(kind), Text(name));
    }

    template <typename... Numbers>
    RigOperand NumberArray(Numbers... values) noexcept {
        const double list[] = {0.0, static_cast<double>(values)...};
        return AddConstant(RigValueType::Float, true, sizeof...(values),
                           Span<const double>(list + 1, sizeof...(values)));
    }

    RigOperand AddConstant(RigValueType type, bool isArray, uint32 count,
                           Span<const double> values) noexcept {
        RigProgramConstant constant;
        constant.type = type;
        constant.isArray = isArray;
        constant.count = count;
        constant.firstNumber = static_cast<uint32>(numbers.Size());
        CHECK(numbers.TryAppend(values));
        return Add(constants, constant, RigOperandTable::Constant);
    }

    RigOperand Work(RigValueType type, bool isArray = false) noexcept {
        return Add(works, RigProgramWork{type, isArray}, RigOperandTable::Work);
    }

    RigOperand Variable(Name name, RigOperand initial, bool isPublic = false) noexcept {
        const RigProgramConstant& constant = constants[initial.Index()];
        RigProgramVariable variable;
        variable.name = name;
        variable.type = constant.type;
        variable.isArray = constant.isArray;
        variable.isPublic = isPublic;
        variable.initial = initial.Index();
        return Add(variables, variable, RigOperandTable::Variable);
    }

    uint32 Node(StringView key, RigValueType anyType = RigValueType::Float,
                Span<const uint8> properties = Span<const uint8>()) noexcept {
        RigProgramNode node;
        node.key = key;
        node.anyType = anyType;
        node.properties = properties;
        CHECK(nodes.TryPushBack(node));
        return static_cast<uint32>(nodes.Size() - 1);
    }

    void Event(RigEvent event, Name name = Name()) noexcept {
        CHECK(events.TryPushBack(RigProgramEvent{event, name, Next()}));
    }

    uint32 Next() const noexcept {
        return static_cast<uint32>(instructions.Size());
    }

    uint32 Emit(RigOpcode opcode, uint32 first = 0, uint32 second = 0, uint32 third = 0) noexcept {
        CHECK(instructions.TryPushBack(RigInstruction{opcode, first, second, third}));
        return Next() - 1;
    }

    // 새 노드 하나를 부른다. 돌려준 것은 노드의 번호다.
    template <typename... Operands>
    uint32 Call(StringView key, Operands... values) noexcept {
        return CallNode(Node(key), values...);
    }

    template <typename... Operands>
    uint32 CallNode(uint32 node, Operands... values) noexcept {
        const RigOperand list[] = {values...};
        (void)Emit(RigOpcode::Call, node, static_cast<uint32>(operands.Size()));
        CHECK(operands.TryAppend(Span<const RigOperand>(list)));
        return node;
    }

    void Copy(RigOperand source, RigOperand target,
              RigValueComponent sourceComponent = RigValueComponent::Whole,
              RigValueComponent targetComponent = RigValueComponent::Whole) noexcept {
        CHECK(copies.TryPushBack(RigProgramCopy{source, target, sourceComponent, targetComponent}));
        (void)Emit(RigOpcode::Copy, static_cast<uint32>(copies.Size() - 1));
    }

    // 조건이 거짓이면 갈 곳을 나중에 PatchJump로 적는다.
    uint32 JumpIfFalse(RigOperand condition) noexcept {
        CHECK(operands.TryPushBack(condition));
        return Emit(RigOpcode::JumpIfFalse, 0, static_cast<uint32>(operands.Size() - 1));
    }

    void PatchJump(uint32 jump) noexcept {
        instructions[jump].first = Next();
    }

    uint32 BeginLoop(RigOperand source, RigOperand index = RigOperand(),
                     RigOperand ratio = RigOperand(), RigOperand element = RigOperand()) noexcept {
        CHECK(loops.TryPushBack(RigProgramLoop{source, index, ratio, element}));
        return Emit(RigOpcode::LoopBegin, static_cast<uint32>(loops.Size() - 1));
    }

    void EndLoop(uint32 begin) noexcept {
        instructions[begin].second = Emit(RigOpcode::LoopEnd, begin);
    }

    Array<RigInstruction> instructions;
    Array<RigOperand> operands;
    Array<RigProgramConstant> constants;
    Array<double> numbers;
    Array<Name> names;
    Array<RigProgramWork> works;
    Array<RigProgramVariable> variables;
    Array<RigProgramNode> nodes;
    Array<RigProgramCopy> copies;
    Array<RigProgramJump> jumps;
    Array<RigProgramLoop> loops;
    Array<RigProgramEvent> events;

private:
    template <typename T>
    static RigOperand Add(Array<T>& table, const T& entry, RigOperandTable kind) noexcept {
        CHECK(table.TryPushBack(entry));
        return RigOperand::Make(kind, static_cast<uint32>(table.Size() - 1));
    }

    double Text(Name name) noexcept {
        CHECK(names.TryPushBack(name));
        return static_cast<double>(names.Size() - 1);
    }
};

// 표, 노드, 계층, 연결한 프로그램, 실행기다. 표를 적고 Start를 부른다.
struct RigProgramScene : RigScene {
    RigProgramScene() noexcept
        : nodes(allocator), tables(allocator), program(allocator), runner(allocator) {
        RegisterTestNodes(nodes);
        log = tables.Variable(Text("log"), tables.NumberArray());
    }

    ErrorCode Link() noexcept {
        RigProgram linked(allocator);
        return linked.Link(tables.View(), nodes, names).Error();
    }

    void Start() noexcept {
        const auto linked = program.Link(tables.View(), nodes, names);
        CHECK(linked);
        if (linked) {
            CHECK(runner.Create(program, hierarchy));
        }
    }

    RigExecuteResult Run(RigEvent event = RigEvent::Forward,
                         uint64 maxInstructions = 1000000) noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        input.maxInstructions = maxInstructions;
        return runner.Execute(program.FindEvent(event), input);
    }

    void Append(RigOperand value) noexcept {
        (void)tables.Call("Test.Append", log, value);
    }

    void Append(double value) noexcept {
        Append(tables.Number(value));
    }

    // 지금까지 적힌 것이 values와 같으면 참이다. 적힌 것은 지운다.
    template <typename... Numbers>
    bool TakeLog(Numbers... values) noexcept {
        const double expected[] = {0.0, static_cast<double>(values)...};
        RigArray& written = runner.Variable(log.Index()).AsArray();
        const Span<const double> found = written.Values<double>();
        bool isSame = found.Size() == sizeof...(values);
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == expected[index + 1];
        }

        written.Clear();
        return isSame;
    }

    RigValueSlot Variable(StringView name) noexcept {
        return runner.Variable(program.FindVariable(Text(name)));
    }

    // GraphEdge의 order와 fromPin을 적은 속성이다.
    Array<uint8> SumProperties(uint32 order, StringView name) noexcept {
        nodegraph::NodePropertyWriter writer(allocator,
                                             GeneratedType<nodegraph::GraphEdge>::Schema());
        CHECK(writer.WriteInteger("order", order));
        CHECK(writer.WriteText("fromPin", name));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    RigNodeRegistry nodes;
    RigTestTables tables;
    RigProgram program;
    RigProgramRunner runner;
    // 실행한 차례를 적는 변수다.
    RigOperand log;
};

} // namespace rocks::rig_test
