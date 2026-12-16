#pragma once

#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeOpTable.h>

// 연산 낮추기 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절). 연산
// 노드의 입력마다 User.In<i> uniform을 잇고 결과를 Particles.R(갱신 단계)에 쓴 그래프를 만들고,
// uniform 값을 넣어 실행한다. 연산 표 입력보다 인자가 많으면 더한 입력 핀(Extra0, Extra1)을 둔다.
namespace rocks::plume_compiler_test {

inline constexpr usize OpTestRows = 4;
inline constexpr usize OpTestMaxComponents = 16;
inline constexpr usize OpTestMaxInputs = 4;
inline constexpr int32 OpTestTrue = -1;
inline constexpr StringView OpTestResult = "Particles.R";
inline constexpr StringView OpTestInputNames[OpTestMaxInputs] = {"User.In0", "User.In1", "User.In2",
                                                                 "User.In3"};
inline constexpr StringView OpTestAddedNames[] = {"Extra0", "Extra1"};

// 입력 하나: 타입 이름과 성분 bit 값이다.
struct OpTestArg {
    StringView type;
    uint32 bits[OpTestMaxComponents] = {};
    usize count = 0;
};

inline OpTestArg OpTestFloats(StringView type, std::initializer_list<float> values) noexcept {
    OpTestArg arg;
    arg.type = type;
    for (const float value : values) {
        Need(arg.count < OpTestMaxComponents, "too many op test components");
        arg.bits[arg.count++] = FloatBits(value);
    }

    return arg;
}

inline OpTestArg OpTestFloat(float value) noexcept {
    return OpTestFloats("float", {value});
}

inline OpTestArg OpTestInts(StringView type, std::initializer_list<int32> values) noexcept {
    OpTestArg arg;
    arg.type = type;
    for (const int32 value : values) {
        Need(arg.count < OpTestMaxComponents, "too many op test components");
        arg.bits[arg.count++] = static_cast<uint32>(value);
    }

    return arg;
}

inline OpTestArg OpTestInt(int32 value) noexcept {
    return OpTestInts("int", {value});
}

// bool uniform은 mask다(참은 모든 bit — 7.12절).
inline OpTestArg OpTestBool(bool value) noexcept {
    return OpTestInts("bool", {value ? OpTestTrue : 0});
}

// 연산 노드다. 인자가 연산 표 입력보다 많으면 addedType 타입의 더한 입력 핀을 둔다.
inline Guid OpTestNode(ScriptEnv& env, ScriptDoc& doc, StringView opName, usize argCount,
                       StringView addedType) noexcept {
    const PlumeOp* info = FindPlumeOp(opName);
    Need(info != nullptr && argCount <= OpTestMaxInputs, "op test input is wrong");
    PlumeOpNodeProperties properties(env.allocator);
    properties.op = env.Intern(opName);
    for (usize index = info->inputs.Size(); index < argCount; ++index) {
        const usize added = index - info->inputs.Size();
        Need(added < sizeof(OpTestAddedNames) / sizeof(OpTestAddedNames[0]),
             "too many op test added inputs");
        Need(static_cast<bool>(
                 properties.addedInputs.TryPushBack(env.Pin({OpTestAddedNames[added], addedType}))),
             "op test added input failed");
    }

    return doc.Add(PlumeNodeKind::Op, properties);
}

// 입력 i의 핀 이름이다(연산 표 입력, 그 뒤는 더한 입력).
inline StringView OpTestPinName(StringView opName, usize index) noexcept {
    const PlumeOp* info = FindPlumeOp(opName);
    Need(info != nullptr, "op test op is missing");
    return index < info->inputs.Size() ? info->inputs[index].name
                                       : OpTestAddedNames[index - info->inputs.Size()];
}

// map → set(Particles.R) → 갱신 출력. value 노드의 valuePin을 R에 잇고 출력 노드를 돌려준다.
inline Guid OpTestWriteResult(ScriptDoc& doc, Guid value, StringView valuePin,
                              StringView resultType) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{OpTestResult, resultType}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(value, valuePin, set, OpTestResult);
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 입력 i는 User.In<i>(args[i].type), 결과는 Particles.R(resultType)인 그래프를 컴파일한다.
inline PlumeCompiledScript OpTestCompile(ScriptEnv& env, ScriptDoc& doc, StringView opName,
                                         Span<const OpTestArg> args, StringView resultType,
                                         StringView addedType = "genericNumeric") noexcept {
    const Guid op = OpTestNode(env, doc, opName, args.Size(), addedType);
    for (usize index = 0; index < args.Size(); ++index) {
        const Guid input =
            doc.Input(OpTestInputNames[index], args[index].type, PlumeInputUsage::Parameter);
        doc.Connect(input, "Output", op, OpTestPinName(opName, index));
    }

    const Guid output = OpTestWriteResult(doc, op, "Result", resultType);
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate);
}

// 컴파일 결과를 실행한다(입력 uniform을 채운다). compiled는 실행보다 오래 산다.
struct OpTestRun {
    OpTestRun(const PlumeCompiledScript& compiled, Span<const OpTestArg> args) noexcept
        : run(compiled, OpTestRows) {
        for (usize index = 0; index < args.Size(); ++index) {
            for (usize component = 0; component < args[index].count; ++component) {
                run.SetUniform(OpTestInputNames[index], static_cast<uint32>(component),
                               args[index].bits[component]);
            }
        }

        run.Execute();
    }

    float Float(uint32 component = 0, usize row = 0) noexcept {
        return run.OutFloat(OpTestResult, component, row);
    }

    uint32 Bits(uint32 component = 0, usize row = 0) noexcept {
        return FloatBits(Float(component, row));
    }

    int32 Int(uint32 component = 0, usize row = 0) noexcept {
        return run.OutInt(OpTestResult, component, row);
    }

    ScriptRun run;
};

} // namespace rocks::plume_compiler_test
