#pragma once

#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Core/Math/RandomStream.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::rig_tools_test {

// 무작위로 만든 rig 그래프다. 컴파일한 프로그램과, 그래프를 규칙대로 직접 따라가는 Evaluate의
// 결과를 견준다(Docs/Design/ControlRig 3.4절).
//
// 실행 노드는 도는 차례로 만들고 값은 먼저 만든 노드에서만 읽으므로 언제나 컴파일된다. 닫힌 갈래의
// 결과를 읽는 것과 갈래마다 다시 계산하는 것이 섞인다.
//
// functionCount를 주면 함수도 만든다(16.10절). 함수는 앞에 만든 함수만 부른다. 입력을 부를 때 한 번
// 담는 것과 출력을 Function Output에 닿을 때 담는 것까지 정의대로 따라간다.
class RandomGraph {
public:
    // maxNodes는 새 갈래와 값을 만들기를 그만두는 노드 수다. debugPercent는 디버그 노드를 만들
    // 확률이다.
    RandomGraph(ToolsEnv& env, uint64 seed, uint32 maxNodes, uint32 debugPercent = 0,
                uint32 functionCount = 0) noexcept
        : scene(env), maxNodes_(maxNodes), debugPercent_(debugPercent), random_(seed),
          nodes_(env.allocator), memos_(env.allocator), functions_(env.allocator),
          log(env.allocator) {
        const StringView names[] = {"v0", "v1", "v2"};
        for (const StringView name : names) {
            const double initial = Number();
            values_[variableCount_++] = initial;
            scene.AddVariable(name, RigValueType::Float, false, Span<const double>(&initial, 1));
        }

        for (uint32 index = 0; index < functionCount; ++index) {
            AddFunction(index + 1);
        }

        maxNodes_ = static_cast<uint32>(nodes_.Size()) + maxNodes;
        firstNode_ = static_cast<int32>(nodes_.Size());
        lastLoopFirst_ = 0;
        lastLoopEnd_ = 0;
        root_ = Line(0, false);
        Attach(scene.lineNode, "Then", root_);
    }

    // 규칙대로 한 번 돈다. 적은 값이 log에, 값을 계산한 횟수가 probes에 남는다.
    void Evaluate() noexcept {
        log.Clear();
        probes = 0;
        memos_.Clear();
        Reset(root_);
        (void)RunLine(root_);
    }

    // 부른 실행 함수와 값 함수의 수다.
    uint32 executedCalls = 0;
    uint32 pureCalls = 0;

    double VariableValue(uint32 index) const noexcept {
        return values_[index];
    }

    CompileScene scene;

private:
    static constexpr int32 NoNode = -1;

    enum class Kind : uint8 {
        Add,
        Less,
        Probe,
        If,
        Select,
        Get,
        Echo,
        Log,
        Debug,
        Set,
        GetLocal,
        SetLocal,
        // 함수의 입력 하나다. 부를 때 담은 값이다.
        Argument,
        // 값 함수를 부르는 노드다. 바로 뒤에 출력마다 하나씩 Result가 있다.
        PureCall,
        PureResult,
        Call,
        CallResult,
        Return,
        Branch,
        Switch,
        Loop,
        Sequence,
        Break,
        Continue
    };

    enum class Signal : uint8 {
        None,
        Break,
        Continue
    };

    struct Input {
        int32 source = NoNode;
        double value = 0.0;
    };

    struct Model {
        Kind kind = Kind::Add;
        Guid id;
        Input inputs[4];
        // 바깥 줄로 돌아오는 갈래다.
        int32 sides[3] = {NoNode, NoNode, NoNode};
        // 줄을 이어 가는 노드다.
        int32 next = NoNode;
        uint32 variable = 0;
        // 부르는 노드와 그 출력이면 함수의 번호다.
        uint32 function = 0;
        // Argument, PureResult, CallResult의 핀 번호다. 0부터 센다.
        uint32 pin = 0;
        // 출력을 읽는 노드가 있는지다.
        bool isRead = false;
        // 실행 노드의 결과다.
        double output = 0.0;
    };

    struct Function {
        uint64 number = 0;
        bool isPure = false;
        uint32 inputCount = 0;
        uint32 outputCount = 0;
        double inputDefaults[3] = {};
        double outputDefaults[2] = {};
        double localDefault = 0.0;
        double local = 0.0;
        // 입력마다 하나씩 이어진 Argument의 첫째다.
        int32 firstArgument = NoNode;
        int32 root = NoNode;
        // Function Output이다. 입력이 출력마다 하나다.
        int32 exit = NoNode;
        // 부른 함수가 Function Output에 닿아 담은 값이다.
        double results[2] = {};
    };

    struct Memo {
        int32 node = 0;
        double value = 0.0;
    };

    // --- 만들기 ---

    double Number() noexcept {
        return static_cast<double>(random_.NextInt32InRange(-3, 3));
    }

    bool Chance(uint32 percent) noexcept {
        return random_.NextUInt32Below(100) < percent;
    }

    // 지금 만드는 그래프에 노드를 더한다.
    Guid AddNode(StringView type) noexcept {
        return builder_ != nullptr ? builder_->Add(type) : scene.Add(type);
    }

    Guid AddNode(StringView type, const Array<uint8>& properties) noexcept {
        return builder_ != nullptr ? builder_->Add(type, properties) : scene.Add(type, properties);
    }

    void ConnectNodes(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        scene.ConnectIn(builder_ != nullptr ? builder_->graph : scene.Main(), from, fromPin, to,
                        toPin);
    }

    void WriteNumber(Guid node, StringView pin, double value) noexcept {
        scene.SetPinIn(builder_ != nullptr ? builder_->graph : scene.Main(), node, pin,
                       Span<const double>(&value, 1));
    }

    int32 AddModel(Kind kind, StringView type) noexcept {
        Model model;
        model.kind = kind;
        model.id = AddNode(type);
        CHECK(nodes_.TryPushBack(model));
        return static_cast<int32>(nodes_.Size() - 1);
    }

    int32 AddVariableModel(Kind kind, StringView type) noexcept {
        const StringView names[] = {"v0", "v1", "v2"};
        Model model;
        model.kind = kind;
        model.variable = random_.NextUInt32Below(variableCount_);
        model.id = AddNode(type, scene.env.Variable(names[model.variable], RigValueType::Float));
        CHECK(nodes_.TryPushBack(model));
        return static_cast<int32>(nodes_.Size() - 1);
    }

    static bool IsFunctionPin(Kind kind) noexcept {
        return kind == Kind::Argument || kind == Kind::PureResult || kind == Kind::CallResult;
    }

    void ConnectValue(int32 source, Guid node, StringView pin) noexcept {
        Model& from = nodes_[source];
        from.isRead = true;
        if (IsFunctionPin(from.kind)) {
            ConnectNodes(from.id, PinKey(PinNumber(from.kind == Kind::Argument, from.pin)), node,
                         pin);
            return;
        }

        const bool isVariable = from.kind == Kind::Get || from.kind == Kind::GetLocal;
        ConnectNodes(from.id,
                     isVariable                ? "Value"
                     : from.kind == Kind::Loop ? "Index"
                                               : "Result",
                     node, pin);
    }

    // 함수의 입력은 1부터, 출력은 11부터다.
    static uint64 PinNumber(bool isInput, uint32 pin) noexcept {
        return pin + (isInput ? 1 : 11);
    }

    static bool HasNumber(Kind kind) noexcept {
        return kind == Kind::Add || kind == Kind::Probe || kind == Kind::If ||
               kind == Kind::Select || kind == Kind::Get || kind == Kind::Echo ||
               kind == Kind::Loop || kind == Kind::GetLocal || IsFunctionPin(kind);
    }

    void Fill(int32 node, uint32 slot, StringView pin, int32 source, double value) noexcept {
        nodes_[node].inputs[slot] = Input{source, value};
        if (source == NoNode) {
            WriteNumber(nodes_[node].id, pin, value);
        } else {
            ConnectValue(source, nodes_[node].id, pin);
        }
    }

    // Float를 내는 노드다. 상수를 쓸 자리면 NoNode다.
    int32 Value(uint32 depth) noexcept {
        const uint32 known = static_cast<uint32>(nodes_.Size()) - static_cast<uint32>(firstNode_);
        if (Chance(45) && known != 0) {
            // 뒤에서부터 찾아 가까운 것을 더 자주 쓴다.
            const uint32 back = random_.NextUInt32Below(math::Min(known, Chance(50) ? 6u : 200u));
            const auto index = static_cast<int32>(nodes_.Size() - 1 - back);
            if (HasNumber(nodes_[index].kind)) {
                return index;
            }
        }

        if (depth == 4 || nodes_.Size() > maxNodes_ || Chance(25)) {
            return NoNode;
        }

        if (!functions_.IsEmpty() && Chance(30)) {
            const uint32 function = random_.NextUInt32Below(static_cast<uint32>(functions_.Size()));
            if (functions_[function].isPure && functions_[function].outputCount != 0) {
                return AddCall(function, depth + 1) + 1 +
                       static_cast<int32>(
                           random_.NextUInt32Below(functions_[function].outputCount));
            }
        }

        if (builder_ != nullptr && Chance(20)) {
            return AddLocalModel(Kind::GetLocal, ControlRigGetVariableNodeKey);
        }

        switch (random_.NextUInt32Below(5)) {
        case 0: {
            const int32 first = Value(depth + 1);
            const int32 second = Value(depth + 1);
            const int32 node = AddModel(Kind::Add, "Test.Add");
            Fill(node, 0, "A", first, Number());
            Fill(node, 1, "B", second, Number());
            return node;
        }
        case 1: {
            const int32 source = Value(depth + 1);
            const int32 node = AddModel(Kind::Probe, "Test.Probe");
            Fill(node, 0, "Value", source, Number());
            return node;
        }
        case 2: {
            const int32 condition = Condition(depth + 1);
            const int32 first = Value(depth + 1);
            const int32 second = Value(depth + 1);
            // 타입을 정할 연결은 읽는 쪽에 늘 있다.
            const int32 node = AddModel(Kind::If, ControlRigIfNodeKey);
            FillCondition(node, condition);
            Fill(node, 1, "True", first, Number());
            Fill(node, 2, "False", second, Number());
            return node;
        }
        case 3: {
            const int32 index = LoopIndex();
            int32 sources[3];
            for (int32& source : sources) {
                source = Value(depth + 1);
            }

            const Array<uint8> count = scene.env.PinCount(3);
            Model model;
            model.kind = Kind::Select;
            model.id = AddNode(ControlRigSelectNodeKey, count);
            CHECK(nodes_.TryPushBack(model));
            const auto node = static_cast<int32>(nodes_.Size() - 1);
            Fill(node, 0, "Index", index, Number());
            const StringView pins[] = {"Value0", "Value1", "Value2"};
            for (uint32 slot = 0; slot < 3; ++slot) {
                Fill(node, slot + 1, pins[slot], sources[slot], Number());
            }

            return node;
        }
        default:
            return AddVariableModel(Kind::Get, ControlRigGetVariableNodeKey);
        }
    }

    // Bool을 내는 노드다. 없으면 NoNode다.
    int32 Condition(uint32 depth) noexcept {
        if (Chance(15)) {
            return NoNode;
        }

        const int32 first = Value(depth);
        const int32 second = Value(depth);
        const int32 node = AddModel(Kind::Less, "Test.Less");
        Fill(node, 0, "A", first, Number());
        Fill(node, 1, "B", second, Number());
        return node;
    }

    void FillCondition(int32 node, int32 condition) noexcept {
        Fill(node, 0, "Condition", condition, Chance(50) ? 1.0 : 0.0);
    }

    // Int를 내는 것은 반복의 Index뿐이다.
    int32 LoopIndex() noexcept {
        for (int32 index = static_cast<int32>(nodes_.Size()) - 1; index >= firstNode_; --index) {
            if (nodes_[index].kind == Kind::Loop && Chance(70)) {
                return index;
            }
        }

        return NoNode;
    }

    void Attach(Guid from, StringView pin, int32 target) noexcept {
        if (target != NoNode) {
            ConnectNodes(from, pin, nodes_[target].id, "Execute");
        }
    }

    int32 AddLocalModel(Kind kind, StringView type) noexcept {
        Model model;
        model.kind = kind;
        model.function = static_cast<uint32>(functions_.Size());
        model.id = AddNode(type, builder_->VariableNode("v0", RigValueType::Float, false, true));
        CHECK(nodes_.TryPushBack(model));
        return static_cast<int32>(nodes_.Size() - 1);
    }

    // 함수를 부르는 노드와 그 출력들을 더하고 부르는 노드의 번호를 돌려준다.
    int32 AddCall(uint32 index, uint32 depth) noexcept {
        const Function function = functions_[index];
        int32 sources[3] = {NoNode, NoNode, NoNode};
        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            sources[pin] = Value(depth);
        }

        Model call;
        call.kind = function.isPure ? Kind::PureCall : Kind::Call;
        call.function = index;
        call.id = AddNode(ControlRigCallFunctionNodeKey,
                          CallFunctionProperties(scene.env, FunctionId(function.number)));
        CHECK(nodes_.TryPushBack(call));
        const auto node = static_cast<int32>(nodes_.Size() - 1);
        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            if (sources[pin] == NoNode && Chance(40)) {
                // 적지 않은 입력은 함수가 정한 값이다.
                nodes_[node].inputs[pin] = Input{NoNode, function.inputDefaults[pin]};
            } else {
                Fill(node, pin, PinKey(PinNumber(true, pin)), sources[pin], Number());
            }
        }

        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            Model result = call;
            result.kind = function.isPure ? Kind::PureResult : Kind::CallResult;
            result.pin = pin;
            CHECK(nodes_.TryPushBack(result));
        }

        return node;
    }

    void AddFunction(uint64 number) noexcept {
        Function function;
        function.number = number;
        function.isPure = Chance(40);
        function.inputCount = random_.NextUInt32Below(4);
        function.outputCount = random_.NextUInt32Below(3);
        function.localDefault = Number();
        FunctionGraph graph(scene, number, function.isPure);
        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            const double value = Number();
            function.inputDefaults[pin] = value;
            graph.Input(PinNumber(true, pin), RigValueType::Float, false,
                        Span<const double>(&value, 1));
        }

        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            const double value = Number();
            function.outputDefaults[pin] = value;
            graph.Output(PinNumber(false, pin), RigValueType::Float, false,
                         Span<const double>(&value, 1));
        }

        // 이름이 rig의 변수와 같다.
        graph.Local("v0", RigValueType::Float, false,
                    Span<const double>(&function.localDefault, 1));
        builder_ = &graph;
        firstNode_ = static_cast<int32>(nodes_.Size());
        lastLoopFirst_ = 0;
        lastLoopEnd_ = 0;
        maxNodes_ = static_cast<uint32>(nodes_.Size()) + 14;
        function.firstArgument = firstNode_;
        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            Model argument;
            argument.kind = Kind::Argument;
            argument.id = graph.entry;
            argument.pin = pin;
            CHECK(nodes_.TryPushBack(argument));
        }

        if (function.isPure) {
            function.exit = AddReturn(function);
        } else {
            function.root = Line(1, false, &function);
            Attach(graph.entry, "Then", function.root);
        }

        builder_ = nullptr;
        graph.Store();
        CHECK(functions_.TryPushBack(function));
    }

    // Function Output이다.
    int32 AddReturn(const Function& function) noexcept {
        int32 sources[2] = {NoNode, NoNode};
        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            sources[pin] = Value(0);
        }

        Model model;
        model.kind = Kind::Return;
        model.function = static_cast<uint32>(functions_.Size());
        model.id = builder_->exit;
        CHECK(nodes_.TryPushBack(model));
        const auto node = static_cast<int32>(nodes_.Size() - 1);
        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            if (sources[pin] == NoNode && Chance(40)) {
                nodes_[node].inputs[pin] = Input{NoNode, function.outputDefaults[pin]};
            } else {
                Fill(node, pin, PinKey(PinNumber(false, pin)), sources[pin], Number());
            }
        }

        return node;
    }

    // Function Output으로 끝나는 실행 노드다. 갈래, 반복, Sequence의 안에 있을 수도 있다.
    int32 ReturningStatement(Function& function) noexcept {
        switch (random_.NextUInt32Below(5)) {
        case 0: {
            const int32 condition = Condition(0);
            const int32 node = AddModel(Kind::Branch, ControlRigBranchNodeKey);
            FillCondition(node, condition);
            function.exit = AddReturn(function);
            nodes_[node].sides[0] = function.exit;
            Attach(nodes_[node].id, "True", function.exit);
            AddSide(node, 1, "False", 2, false);
            return node;
        }
        case 1: {
            const int32 node = AddModel(Kind::Loop, ControlRigForLoopNodeKey);
            Fill(node, 0, "Count", NoNode, static_cast<double>(random_.NextUInt32Below(4)));
            function.exit = AddReturn(function);
            nodes_[node].sides[0] = function.exit;
            Attach(nodes_[node].id, "Body", function.exit);
            return node;
        }
        case 2: {
            const int32 node = AddModel(Kind::Sequence, ControlRigSequenceNodeKey);
            function.exit = AddReturn(function);
            nodes_[node].sides[0] = function.exit;
            Attach(nodes_[node].id, "Then0", function.exit);
            // 출력을 담은 뒤에 변수가 바뀐다.
            const int32 set = AddVariableModel(Kind::Set, ControlRigSetVariableNodeKey);
            Fill(set, 0, "Value", NoNode, Number());
            nodes_[node].next = set;
            Attach(nodes_[node].id, "Then1", set);
            return node;
        }
        default:
            function.exit = AddReturn(function);
            return function.exit;
        }
    }

    // 뒤에 올 실행 노드가 이어지는 핀이다.
    StringView NextPinOf(int32 node) const noexcept {
        const Kind kind = nodes_[node].kind;
        return kind == Kind::Branch || kind == Kind::Switch || kind == Kind::Loop ? "Completed"
               : kind == Kind::Sequence                                           ? "Then1"
                                                                                  : "Then";
    }

    // 실행 줄 하나를 만든다. 첫 노드를 돌려준다. 비어 있으면 NoNode다. function을 주면 그 함수의
    // Function Output으로 끝난다.
    int32 Line(uint32 depth, bool isInLoop, Function* function = nullptr) noexcept {
        const uint32 length = depth == 0 ? 6 : random_.NextUInt32Below(4);
        int32 first = NoNode;
        int32 last = NoNode;
        const auto append = [&](int32 node) noexcept {
            (last == NoNode ? first : nodes_[last].next) = node;
            if (last != NoNode) {
                Attach(nodes_[last].id, NextPinOf(last), node);
            }

            last = node;
        };
        for (uint32 index = 0; index < length && nodes_.Size() < maxNodes_; ++index) {
            append(Statement(depth, isInLoop));
            if (nodes_[last].kind == Kind::Break || nodes_[last].kind == Kind::Continue) {
                break;
            }
        }

        if (function != nullptr) {
            append(ReturningStatement(*function));
        }

        return first;
    }

    void AddSide(int32 node, uint32 side, StringView pin, uint32 depth, bool isInLoop) noexcept {
        const int32 line = Line(depth + 1, isInLoop);
        nodes_[node].sides[side] = line;
        Attach(nodes_[node].id, pin, line);
    }

    // 어떤 차례에만 반복에서 나가는 분기다. 뒤의 노드가 앞 차례에만 돈다.
    int32 LeavingBranch() noexcept {
        const int32 index = LoopIndex();
        const int32 condition = AddModel(Kind::Less, "Test.Less");
        const bool isLater = Chance(70);
        Fill(condition, isLater ? 0 : 1, isLater ? "A" : "B", NoNode, isLater ? 0.0 : 1.0);
        Fill(condition, isLater ? 1 : 0, isLater ? "B" : "A", index, Number());
        const int32 node = AddModel(Kind::Branch, ControlRigBranchNodeKey);
        FillCondition(node, condition);
        const int32 leave = Chance(50) ? AddModel(Kind::Break, ControlRigBreakNodeKey)
                                       : AddModel(Kind::Continue, ControlRigContinueNodeKey);
        nodes_[node].sides[0] = leave;
        Attach(nodes_[node].id, "True", leave);
        return node;
    }

    int32 LogValue(int32 source) noexcept {
        const int32 node = AddModel(Kind::Log, "Test.Append");
        const Guid log = AddNode(ControlRigGetVariableNodeKey,
                                 scene.env.Variable("log", RigValueType::Float, true));
        ConnectNodes(log, "Value", nodes_[node].id, "Values");
        Fill(node, 0, "Value", source, Number());
        return node;
    }

    // 끝난 반복의 몸통에 있는 실행 노드다. 없으면 NoNode다.
    int32 LoopResult() noexcept {
        for (int32 index = lastLoopEnd_ - 1; index >= lastLoopFirst_; --index) {
            if (nodes_[index].kind == Kind::Echo && Chance(60)) {
                return index;
            }
        }

        return NoNode;
    }

    int32 Statement(uint32 depth, bool isInLoop) noexcept {
        if (debugPercent_ != 0 && Chance(debugPercent_)) {
            // 뒤의 노드가 여기서 처음 계산한 값을 자주 다시 읽는다.
            const int32 source = Value(0);
            const int32 node = AddModel(Kind::Debug, "Test.Debug");
            Fill(node, 0, "Value", source, Number());
            return node;
        }

        if (Chance(35)) {
            if (const int32 result = LoopResult(); result != NoNode) {
                return LogValue(result);
            }
        }

        if (isInLoop && Chance(25)) {
            return LeavingBranch();
        }

        if (!functions_.IsEmpty() && Chance(25)) {
            const uint32 function = random_.NextUInt32Below(static_cast<uint32>(functions_.Size()));
            if (!functions_[function].isPure) {
                return AddCall(function, 0);
            }
        }

        if (builder_ != nullptr && Chance(15)) {
            const int32 source = Value(0);
            const int32 node = AddLocalModel(Kind::SetLocal, ControlRigSetVariableNodeKey);
            Fill(node, 0, "Value", source, Number());
            return node;
        }

        const uint32 choice = random_.NextUInt32Below(depth < 3 ? 13 : 7);
        switch (choice) {
        case 0:
        case 1:
        case 2:
            return LogValue(Value(0));
        case 3:
        case 4: {
            const int32 source = Value(0);
            const int32 node = AddModel(Kind::Echo, "Test.Echo");
            Fill(node, 0, "Value", source, Number());
            return node;
        }
        case 5: {
            const int32 source = Value(0);
            const int32 node = AddVariableModel(Kind::Set, ControlRigSetVariableNodeKey);
            Fill(node, 0, "Value", source, Number());
            return node;
        }
        case 6:
            if (isInLoop && Chance(50)) {
                return Chance(50) ? AddModel(Kind::Break, ControlRigBreakNodeKey)
                                  : AddModel(Kind::Continue, ControlRigContinueNodeKey);
            }

            [[fallthrough]];
        case 7:
        case 8: {
            const int32 condition = Condition(0);
            const int32 node = AddModel(Kind::Branch, ControlRigBranchNodeKey);
            FillCondition(node, condition);
            if (depth < 3) {
                AddSide(node, 0, "True", depth, isInLoop);
                AddSide(node, 1, "False", depth, isInLoop);
            }

            return node;
        }
        case 9: {
            const int32 index = LoopIndex();
            const int32 node = AddModel(Kind::Switch, ControlRigSwitchNodeKey);
            Fill(node, 0, "Value", index, Number());
            AddSide(node, 0, "Case0", depth, isInLoop);
            AddSide(node, 1, "Case1", depth, isInLoop);
            AddSide(node, 2, "Default", depth, isInLoop);
            return node;
        }
        case 10:
        case 11: {
            const int32 count = LoopIndex();
            const int32 node = AddModel(Kind::Loop, ControlRigForLoopNodeKey);
            // 두 번은 돌아야 앞 차례의 값이 남는 것을 볼 수 있다.
            Fill(node, 0, "Count", count,
                 Chance(70) ? static_cast<double>(2 + random_.NextUInt32Below(3)) : Number());
            AddSide(node, 0, "Body", depth, true);
            lastLoopFirst_ = node + 1;
            lastLoopEnd_ = static_cast<int32>(nodes_.Size());
            return node;
        }
        default: {
            const int32 node = AddModel(Kind::Sequence, ControlRigSequenceNodeKey);
            AddSide(node, 0, "Then0", depth, isInLoop);
            return node;
        }
        }
    }

    // --- 규칙대로 돌기 ---

    double Read(const Input& input) noexcept {
        return input.source == NoNode ? input.value : Compute(input.source);
    }

    double Compute(int32 node) noexcept {
        const Model& model = nodes_[node];
        switch (model.kind) {
        case Kind::Get:
            return values_[model.variable];
        case Kind::GetLocal:
            return functions_[model.function].local;
        case Kind::Argument:
        case Kind::CallResult:
        case Kind::Echo:
        case Kind::Loop:
            return model.output;
        default:
            break;
        }

        // 열린 블록에서 계산한 것이 있으면 그것이다.
        for (const Memo& memo : memos_) {
            if (memo.node == node) {
                return memo.value;
            }
        }

        if (model.kind == Kind::PureResult) {
            return ComputeCall(node);
        }

        double value = 0.0;
        switch (model.kind) {
        case Kind::Add: {
            const double first = Read(model.inputs[0]);
            value = first + Read(model.inputs[1]);
            break;
        }
        case Kind::Less: {
            const double first = Read(model.inputs[0]);
            value = first < Read(model.inputs[1]) ? 1.0 : 0.0;
            break;
        }
        case Kind::Probe:
            value = Read(model.inputs[0]);
            ++probes;
            break;
        case Kind::If:
            value = Choose(model.inputs[Read(model.inputs[0]) != 0.0 ? 1 : 2]);
            break;
        case Kind::Select: {
            const double index = Read(model.inputs[0]);
            value = Choose(
                model.inputs[index == 1.0 || index == 2.0 ? static_cast<int32>(index) + 1 : 1]);
            break;
        }
        default:
            CHECK(false);
            break;
        }

        CHECK(memos_.TryPushBack(Memo{node, value}));
        return value;
    }

    // 부르는 노드의 입력을 모두 한 번 읽어 함수의 입력에 담고 지역 변수를 되돌린다.
    void Bind(int32 call) noexcept {
        double values[3] = {};
        Function& function = functions_[nodes_[call].function];
        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            values[pin] = Read(nodes_[call].inputs[pin]);
        }

        for (uint32 pin = 0; pin < function.inputCount; ++pin) {
            nodes_[function.firstArgument + static_cast<int32>(pin)].output = values[pin];
        }

        function.local = function.localDefault;
    }

    // 값 함수의 출력 result를 계산한다. 읽는 출력을 모두 함께 계산해 둔다.
    double ComputeCall(int32 result) noexcept {
        const int32 call = result - 1 - static_cast<int32>(nodes_[result].pin);
        const Function& function = functions_[nodes_[call].function];
        ++pureCalls;
        Bind(call);
        // 함수 안의 값은 이 부름에서만 다시 쓴다.
        const usize outer = memos_.Size();
        double values[2] = {};
        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            if (nodes_[call + 1 + static_cast<int32>(pin)].isRead) {
                values[pin] = Read(nodes_[function.exit].inputs[pin]);
            }
        }

        CHECK(memos_.TryResize(outer));
        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            const int32 each = call + 1 + static_cast<int32>(pin);
            if (nodes_[each].isRead) {
                CHECK(memos_.TryPushBack(Memo{each, values[pin]}));
            }
        }

        return values[nodes_[result].pin];
    }

    Signal RunCall(int32 call) noexcept {
        const Function& function = functions_[nodes_[call].function];
        ++executedCalls;
        Bind(call);
        const uint32 index = nodes_[call].function;
        const usize outer = memos_.Size();
        Reset(function.root);
        functions_[index].results[0] = 0.0;
        functions_[index].results[1] = 0.0;
        // 부르는 노드의 출력 가운데 읽는 것만 계산한다.
        const int32 outerCall = call_;
        call_ = call;
        const Signal signal = RunLine(function.root);
        call_ = outerCall;
        CHECK(memos_.TryResize(outer));
        for (uint32 pin = 0; pin < function.outputCount; ++pin) {
            nodes_[call + 1 + static_cast<int32>(pin)].output = function.results[pin];
        }

        return signal;
    }

    // 고른 입력은 안쪽 블록에서 계산한다.
    double Choose(const Input& input) noexcept {
        const usize outer = memos_.Size();
        const double value = Read(input);
        CHECK(memos_.TryResize(outer));
        return value;
    }

    // 블록을 시작할 때 그 안의 실행 노드의 결과는 모두 기본값이다.
    void Reset(int32 line) noexcept {
        for (int32 node = line; node != NoNode; node = nodes_[node].next) {
            nodes_[node].output = 0.0;
            if (nodes_[node].kind == Kind::Call) {
                const uint32 count = functions_[nodes_[node].function].outputCount;
                for (uint32 pin = 0; pin < count; ++pin) {
                    nodes_[node + 1 + static_cast<int32>(pin)].output = 0.0;
                }
            }

            for (const int32 side : nodes_[node].sides) {
                Reset(side);
            }
        }
    }

    Signal RunBlock(int32 line) noexcept {
        const usize outer = memos_.Size();
        Reset(line);
        const Signal signal = RunLine(line);
        CHECK(memos_.TryResize(outer));
        return signal;
    }

    Signal RunLine(int32 line) noexcept {
        for (int32 node = line; node != NoNode; node = nodes_[node].next) {
            const Signal signal = RunNode(node);
            if (signal != Signal::None) {
                return signal;
            }
        }

        return Signal::None;
    }

    Signal RunNode(int32 node) noexcept {
        Model& model = nodes_[node];
        switch (model.kind) {
        case Kind::Log:
            CHECK(log.TryPushBack(Read(model.inputs[0])));
            return Signal::None;
        case Kind::Debug:
            (void)Read(model.inputs[0]);
            return Signal::None;
        case Kind::Echo:
            model.output = Read(model.inputs[0]);
            return Signal::None;
        case Kind::Set:
            values_[model.variable] = Read(model.inputs[0]);
            return Signal::None;
        case Kind::SetLocal:
            functions_[model.function].local = Read(model.inputs[0]);
            return Signal::None;
        case Kind::Call:
            return RunCall(node);
        case Kind::Return: {
            Function& function = functions_[model.function];
            for (uint32 pin = 0; pin < function.outputCount; ++pin) {
                if (nodes_[call_ + 1 + static_cast<int32>(pin)].isRead) {
                    function.results[pin] = Read(model.inputs[pin]);
                }
            }

            return Signal::None;
        }
        case Kind::Branch:
            return RunBlock(model.sides[Read(model.inputs[0]) != 0.0 ? 0 : 1]);
        case Kind::Switch: {
            const double value = Read(model.inputs[0]);
            return RunBlock(model.sides[value == 0.0 ? 0 : value == 1.0 ? 1 : 2]);
        }
        case Kind::Loop: {
            const double count = Read(model.inputs[0]);
            for (double index = 0.0; index < count; index += 1.0) {
                model.output = index;
                if (RunBlock(model.sides[0]) == Signal::Break) {
                    break;
                }
            }

            return Signal::None;
        }
        case Kind::Sequence:
            return RunLine(model.sides[0]);
        case Kind::Break:
            return Signal::Break;
        case Kind::Continue:
            return Signal::Continue;
        default:
            break;
        }

        CHECK(false);
        return Signal::None;
    }

    // 지금 만드는 함수다. 주 그래프를 만들 때는 nullptr이다.
    FunctionGraph* builder_ = nullptr;
    // 지금 만드는 그래프의 첫 노드다.
    int32 firstNode_ = 0;
    // 지금 도는 함수를 부른 노드다.
    int32 call_ = NoNode;
    // 마지막으로 끝난 반복의 몸통이다.
    int32 lastLoopFirst_ = 0;
    int32 lastLoopEnd_ = 0;
    uint32 maxNodes_ = 0;
    uint32 debugPercent_ = 0;
    RandomStream random_;
    Array<Model> nodes_;
    Array<Memo> memos_;
    Array<Function> functions_;
    double values_[3] = {};
    uint32 variableCount_ = 0;
    int32 root_ = NoNode;

public:
    Array<double> log;
    uint32 probes = 0;
};

} // namespace rocks::rig_tools_test
