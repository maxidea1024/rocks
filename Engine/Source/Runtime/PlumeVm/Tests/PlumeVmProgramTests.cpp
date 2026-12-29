#include "PlumeVmTestSupport.h"

#include <Base/InitializerList.h>

#include <Core/Text/StringView.h>

// PU1 프로그램 형식·조립기·검증기 시험이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.10·7.11절): 연산
// 표가 UE VVM_OP_XM_LIST 앞 98개와 같은 순서·입력 수인지, 조립·읽기·쓰기 왕복의 byte 동일성, 검증기
// 규칙마다 거부 사유·자리.
namespace plume_vm_program_tests_file {

using namespace rocks;
using namespace rocks::plume_vm_test;

namespace {

// UE 5.8 Engine/Source/Runtime/VectorVM/Public/VectorVM.h VVM_OP_XM_LIST 앞 98개(done–iasf)다.
constexpr const char* UeOpNames[] = {"done",
                                     "add",
                                     "sub",
                                     "mul",
                                     "div",
                                     "mad",
                                     "lerp",
                                     "rcp",
                                     "rsq",
                                     "sqrt",
                                     "neg",
                                     "abs",
                                     "exp",
                                     "exp2",
                                     "log",
                                     "log2",
                                     "sin",
                                     "cos",
                                     "tan",
                                     "asin",
                                     "acos",
                                     "atan",
                                     "atan2",
                                     "ceil",
                                     "floor",
                                     "fmod",
                                     "frac",
                                     "trunc",
                                     "clamp",
                                     "min",
                                     "max",
                                     "pow",
                                     "round",
                                     "sign",
                                     "step",
                                     "random",
                                     "noise",
                                     "cmplt",
                                     "cmple",
                                     "cmpgt",
                                     "cmpge",
                                     "cmpeq",
                                     "cmpneq",
                                     "select",
                                     "addi",
                                     "subi",
                                     "muli",
                                     "divi",
                                     "clampi",
                                     "mini",
                                     "maxi",
                                     "absi",
                                     "negi",
                                     "signi",
                                     "randomi",
                                     "cmplti",
                                     "cmplei",
                                     "cmpgti",
                                     "cmpgei",
                                     "cmpeqi",
                                     "cmpneqi",
                                     "bit_and",
                                     "bit_or",
                                     "bit_xor",
                                     "bit_not",
                                     "bit_lshift",
                                     "bit_rshift",
                                     "logic_and",
                                     "logic_or",
                                     "logic_xor",
                                     "logic_not",
                                     "f2i",
                                     "i2f",
                                     "f2b",
                                     "b2f",
                                     "i2b",
                                     "b2i",
                                     "inputdata_float",
                                     "inputdata_int32",
                                     "inputdata_half",
                                     "inputdata_noadvance_float",
                                     "inputdata_noadvance_int32",
                                     "inputdata_noadvance_half",
                                     "outputdata_float",
                                     "outputdata_int32",
                                     "outputdata_half",
                                     "acquireindex",
                                     "external_func_call",
                                     "exec_index",
                                     "noise2D",
                                     "noise3D",
                                     "enter_stat_scope",
                                     "exit_stat_scope",
                                     "update_id",
                                     "acquire_id",
                                     "half_to_float",
                                     "fasi",
                                     "iasf"};

// 헤더 필드의 byte 위치다(7.10절).
constexpr usize MagicAt = 0;
constexpr usize FormatVersionAt = 4;
constexpr usize OpTableVersionAt = 8;
constexpr usize FlagsAt = 12;
constexpr usize RegisterCountAt = 16;
constexpr usize UniformCountAt = 20;
constexpr usize DataSetCountAt = 22;
constexpr usize ExternalCountAt = 24;
constexpr usize StatScopeCountAt = 26;
constexpr usize CodeWordCountAt = 28;

void PutU16(Array<uint8>& bytes, usize at, uint16 value) noexcept {
    bytes[at] = static_cast<uint8>(value);
    bytes[at + 1] = static_cast<uint8>(value >> 8);
}

void PutU32(Array<uint8>& bytes, usize at, uint32 value) noexcept {
    PutU16(bytes, at, static_cast<uint16>(value));
    PutU16(bytes, at + 2, static_cast<uint16>(value >> 16));
}

// x를 읽어 1을 더해 내는 최소 프로그램이다.
void BuildMinimal(PlumeVmProgramBuilder& builder) noexcept {
    const uint16 dataSet = builder.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const uint16 x = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, x});
    builder.Emit(PlumeVmOp::Add, {x, builder.LiteralFloat(1.0f), x});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, x});
    builder.Emit(PlumeVmOp::Done, {});
}

// 거부를 확인한다: 읽기 실패, 사유, ErrorCode, 실패한 프로그램은 비어 있음.
bool Rejected(const LoadOutcome& outcome, PlumeVmLoadError error,
              ErrorCode code = ErrorCode::CorruptData) noexcept {
    return !outcome.loaded && outcome.emptyOnFailure && outcome.rejection.error == error &&
           outcome.error == code;
}

} // namespace

TEST(PlumeVm_OpTableMatchesUnrealOrder) {
    static_assert(sizeof(UeOpNames) / sizeof(UeOpNames[0]) == PlumeVmOpCount);
    for (uint16 index = 0; index < PlumeVmOpCount; ++index) {
        const PlumeVmOpInfo& info = PlumeVmOpInfoOf(static_cast<PlumeVmOp>(index));
        CHECK(static_cast<uint16>(info.op) == index);
        CHECK(StringView(info.name) == StringView(UeOpNames[index]));
    }

    CHECK(PlumeVmOpInfoOf(PlumeVmOp::Mad).inputCount == 3);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::Select).inputCount == 3);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::Noise3D).inputCount == 3);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::Random).inputCount == 1);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::Atan2).inputCount == 2);
    CHECK(PlumeVmFixedWordCount(PlumeVmOpInfoOf(PlumeVmOp::Mad)) == 5);
    CHECK(PlumeVmFixedWordCount(PlumeVmOpInfoOf(PlumeVmOp::InputDataHalf)) == 4);
    CHECK(PlumeVmFixedWordCount(PlumeVmOpInfoOf(PlumeVmOp::AcquireId)) == 4);
    CHECK(PlumeVmFixedWordCount(PlumeVmOpInfoOf(PlumeVmOp::UpdateId)) == 3);
    CHECK(PlumeVmFixedWordCount(PlumeVmOpInfoOf(PlumeVmOp::ExitStatScope)) == 1);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::InputDataNoAdvanceHalf).noAdvance);
    CHECK(PlumeVmOpInfoOf(PlumeVmOp::InputDataNoAdvanceHalf).component ==
          PlumeVmComponentKind::Half);
}

TEST(PlumeVm_BuilderLoadSaveRoundTrip) {
    PlumeVmProgramBuilder builder;
    const uint16 particles = builder.AddDataSet({{2, 1, 1}, {1, 1, 1}});
    const uint16 spawn = builder.AddDataSet({{0, 0, 0}, {0, 1, 0}});
    const uint16 external =
        builder.AddExternal(7, "SampleCurve", 1, 2, PlumeVmExternalRequiresSerial);
    const uint16 scope = builder.AddStatScope("Update");
    const uint16 x = builder.AddRegister();
    const uint16 y = builder.AddRegister();
    const uint16 id = builder.AddRegister();
    const uint16 half = builder.AddRegister();
    const uint16 out0 = builder.AddRegister();
    const uint16 newId = builder.AddRegister();
    const uint16 tag = builder.AddRegister();
    builder.Emit(PlumeVmOp::EnterStatScope, {scope});
    builder.Emit(PlumeVmOp::InputDataFloat, {particles, 0, x});
    builder.Emit(PlumeVmOp::InputDataNoAdvanceFloat, {particles, 1, y});
    builder.Emit(PlumeVmOp::InputDataInt32, {particles, 0, id});
    builder.Emit(PlumeVmOp::InputDataHalf, {particles, 0, half});
    builder.Emit(PlumeVmOp::Mad, {x, builder.Uniform(1), y, x});
    builder.Emit(PlumeVmOp::ExternalFuncCall, {external, x, out0, PlumeVmDiscardOperand});
    builder.Emit(PlumeVmOp::AcquireIndex, {particles, builder.Uniform(0)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, 0, out0});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 0, id});
    builder.Emit(PlumeVmOp::OutputDataHalf, {particles, 0, half});
    builder.Emit(PlumeVmOp::UpdateId, {particles, id});
    builder.Emit(PlumeVmOp::AcquireId, {spawn, newId, tag});
    builder.Emit(PlumeVmOp::AcquireIndex, {spawn, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {spawn, 0, newId});
    builder.Emit(PlumeVmOp::ExitStatScope, {});
    builder.Emit(PlumeVmOp::Done, {});
    const Array<uint8> bytes = Assemble(builder);

    // 같은 호출 순서는 같은 byte다.
    CHECK(SameBytes(Assemble(builder).View(), bytes.View()));

    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    REQUIRE(static_cast<bool>(PlumeVmProgram::Load(bytes.View(), program, rejection)));
    CHECK(program.RegisterCount() == 7);
    CHECK(program.UniformCount() == 2);
    CHECK(program.Literals().Size() == 1);
    CHECK(program.ConstantCount() == 3);
    CHECK(program.DataSetCount() == 2);
    CHECK(program.DataSet(particles).inputs[0] == 2);
    CHECK(program.DataSet(particles).outputs[2] == 1);
    REQUIRE(program.ExternalCount() == 1);
    CHECK(program.External(0).name == StringView("SampleCurve"));
    CHECK(program.External(0).portSlot == 7);
    CHECK(program.External(0).inputCount == 1);
    CHECK(program.External(0).outputCount == 2);
    CHECK(program.RequiresSerial());
    REQUIRE(program.StatScopeCount() == 1);
    CHECK(program.StatScopeName(0) == StringView("Update"));
    CHECK(program.UsesAcquireIndex(particles) && program.UsesAcquireIndex(spawn));
    CHECK(program.UsesUpdateId(particles) && !program.UsesUpdateId(spawn));
    CHECK(program.UsesAcquireId(spawn) && !program.UsesAcquireId(particles));
    CHECK(program.ReadsInputRows(particles) && program.ReadsInputFirstRow(particles));
    CHECK(!program.ReadsInputRows(spawn));
    CHECK(program.InstructionOffsets().Size() == 17);
    // Uniform 표지는 프로그램 상수 수(1) 뒤 slot으로 고쳐졌다(mad 둘째 입력 = uniform 1).
    const uint32 mad = program.InstructionOffsets()[5];
    CHECK(program.Code()[mad] == static_cast<uint16>(PlumeVmOp::Mad));
    CHECK(program.Code()[mad + 2] == (PlumeVmConstantBit | 2));

    Array<uint8> saved(TestAllocator());
    REQUIRE(static_cast<bool>(program.Save(saved)));
    CHECK(SameBytes(saved.View(), bytes.View()));
}

TEST(PlumeVm_LoadRejectsHeaderAndLength) {
    PlumeVmProgramBuilder builder;
    BuildMinimal(builder);
    const Array<uint8> valid = Assemble(builder);
    REQUIRE(TryLoad(valid.View()).loaded);

    auto patched = [&](usize at, uint32 value, bool wide) noexcept {
        Array<uint8> bytes(TestAllocator());
        Need(static_cast<bool>(bytes.TryAppend(valid.View())), "copy failed");
        if (wide) {
            PutU32(bytes, at, value);
        } else {
            PutU16(bytes, at, static_cast<uint16>(value));
        }

        return TryLoad(bytes.View());
    };

    CHECK(Rejected(patched(MagicAt, 0x12345678u, true), PlumeVmLoadError::BadMagic));
    // 옛 판(1 — 행 난수 카운터 flag 전)과 다음 판은 다시 쿠킹을 요구한다.
    for (const uint32 version : {PlumeVmFormatVersion - 1, PlumeVmFormatVersion + 1}) {
        CHECK(Rejected(patched(FormatVersionAt, version, true),
                       PlumeVmLoadError::UnsupportedFormatVersion, ErrorCode::Unsupported));
    }

    CHECK(Rejected(patched(OpTableVersionAt, 0, true), PlumeVmLoadError::OpTableVersionMismatch,
                   ErrorCode::Unsupported));
    CHECK(Rejected(patched(FlagsAt, 1, true), PlumeVmLoadError::BadFlags));
    CHECK(Rejected(patched(RegisterCountAt, PlumeVmMaxRegisters + 1, false),
                   PlumeVmLoadError::LimitExceeded));
    CHECK(Rejected(patched(DataSetCountAt, PlumeVmMaxDataSets + 1, false),
                   PlumeVmLoadError::LimitExceeded));
    CHECK(Rejected(patched(ExternalCountAt, PlumeVmMaxExternals + 1, false),
                   PlumeVmLoadError::LimitExceeded));
    CHECK(Rejected(patched(StatScopeCountAt, PlumeVmMaxStatScopes + 1, false),
                   PlumeVmLoadError::LimitExceeded));
    CHECK(Rejected(patched(CodeWordCountAt, PlumeVmMaxCodeWords + 1, true),
                   PlumeVmLoadError::LimitExceeded));
    // 프로그램 상수 + 호출자 상수가 상수 피연산자 칸(15 bit)을 넘는다.
    CHECK(Rejected(patched(UniformCountAt, PlumeVmMaxConstants, false),
                   PlumeVmLoadError::LimitExceeded));

    CHECK(Rejected(TryLoad(Span<const uint8>()), PlumeVmLoadError::Truncated));
    CHECK(Rejected(TryLoad(Span<const uint8>(valid.Data(), 3)), PlumeVmLoadError::Truncated));
    CHECK(Rejected(TryLoad(Span<const uint8>(valid.Data(), 20)), PlumeVmLoadError::Truncated));
    CHECK(Rejected(TryLoad(Span<const uint8>(valid.Data(), valid.Size() - 1)),
                   PlumeVmLoadError::Truncated));
    Array<uint8> longer(TestAllocator());
    REQUIRE(static_cast<bool>(longer.TryAppend(valid.View())));
    REQUIRE(static_cast<bool>(longer.TryPushBack(0)));
    const LoadOutcome trailing = TryLoad(longer.View());
    CHECK(Rejected(trailing, PlumeVmLoadError::TrailingBytes));
    CHECK(trailing.rejection.offset == valid.Size());
}

TEST(PlumeVm_VerifierRejectsInstructionStream) {
    {
        // 표 밖 opcode.
        PlumeVmProgramBuilder builder;
        builder.EmitRaw(PlumeVmOpCount);
        builder.Emit(PlumeVmOp::Done, {});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadOpcode));
        CHECK(outcome.rejection.offset == 0);
    }

    {
        // 명령이 code 끝을 넘는다(add의 출력 word가 없다).
        PlumeVmProgramBuilder builder;
        builder.SetRegisterCount(1);
        builder.EmitRaw(static_cast<uint16>(PlumeVmOp::Add));
        builder.EmitRaw(PlumeVmConstantBit);
        builder.EmitRaw(PlumeVmConstantBit);
        builder.LiteralFloat(1.0f);
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOpcode));
    }

    {
        // done이 없다.
        PlumeVmProgramBuilder builder;
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::ExecIndex, {r});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadDone));
        CHECK(outcome.rejection.offset == 2);
    }

    {
        // done 뒤에 명령이 있다.
        PlumeVmProgramBuilder builder;
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::Done, {});
        builder.Emit(PlumeVmOp::ExecIndex, {r});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadDone));
        CHECK(outcome.rejection.offset == 1);
    }

    {
        // done이 둘이다.
        PlumeVmProgramBuilder builder;
        builder.Emit(PlumeVmOp::Done, {});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadDone));
    }

    {
        // 빈 code.
        PlumeVmProgramBuilder builder;
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadDone));
    }
}

TEST(PlumeVm_VerifierRejectsOperands) {
    {
        // register 번호가 registerCount 이상이다.
        PlumeVmProgramBuilder builder;
        builder.AddRegister();
        builder.Emit(PlumeVmOp::ExecIndex, {1});
        builder.Emit(PlumeVmOp::Done, {});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadOperand));
        CHECK(outcome.rejection.offset == 1);
    }

    {
        // 상수 slot이 범위 밖이다.
        PlumeVmProgramBuilder builder;
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::Neg, {static_cast<uint16>(PlumeVmConstantBit | 3), r});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }

    {
        // 출력 자리에 상수.
        PlumeVmProgramBuilder builder;
        builder.AddRegister();
        const uint16 one = builder.LiteralFloat(1.0f);
        builder.Emit(PlumeVmOp::Neg, {one, one});
        builder.Emit(PlumeVmOp::Done, {});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadOperand));
        CHECK(outcome.rejection.offset == 2);
    }

    {
        // dataSet 번호가 범위 밖이다.
        PlumeVmProgramBuilder builder;
        builder.AddDataSet({{1, 0, 0}, {0, 0, 0}});
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::InputDataFloat, {1, 0, r});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }

    {
        // component 번호가 그 형의 component 수 이상이다(float 1개, half 0개).
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet({{1, 0, 0}, {0, 0, 0}});
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::InputDataHalf, {dataSet, 0, r});
        builder.Emit(PlumeVmOp::Done, {});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::BadOperand));
        CHECK(outcome.rejection.offset == 2);
    }

    {
        // 출력 component 번호가 그 형의 출력 component 수 이상이다(int32 출력 1개).
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet({{0, 0, 0}, {0, 1, 0}});
        const uint16 r = builder.AddRegister();
        builder.Emit(PlumeVmOp::ExecIndex, {r});
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
        builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 1, r});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }

    {
        // 외부 함수 번호가 범위 밖이다.
        PlumeVmProgramBuilder builder;
        builder.Emit(PlumeVmOp::ExternalFuncCall, {0});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }

    {
        // 버림 피연산자는 외부 함수 출력에만 된다(입력이면 범위 밖 상수).
        PlumeVmProgramBuilder builder;
        const uint16 external = builder.AddExternal(0, "Sink", 1, 0);
        builder.Emit(PlumeVmOp::ExternalFuncCall, {external, PlumeVmDiscardOperand});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }

    {
        // 외부 함수 출력에 상수는 안 되고 버림은 된다.
        PlumeVmProgramBuilder builder;
        const uint16 external = builder.AddExternal(0, "Source", 0, 2);
        builder.AddRegister();
        builder.Emit(PlumeVmOp::ExternalFuncCall, {external, 0, PlumeVmDiscardOperand});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(TryLoadBuilt(builder).loaded);

        PlumeVmProgramBuilder constantOut;
        const uint16 external2 = constantOut.AddExternal(0, "Source", 0, 1);
        constantOut.Emit(PlumeVmOp::ExternalFuncCall, {external2, constantOut.LiteralInt(0)});
        constantOut.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(constantOut), PlumeVmLoadError::BadOperand));
    }

    {
        // stat scope 번호가 범위 밖이다.
        PlumeVmProgramBuilder builder;
        builder.Emit(PlumeVmOp::EnterStatScope, {0});
        builder.Emit(PlumeVmOp::ExitStatScope, {});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOperand));
    }
}

TEST(PlumeVm_VerifierRejectsReadBeforeWrite) {
    PlumeVmProgramBuilder builder;
    const uint16 a = builder.AddRegister();
    const uint16 b = builder.AddRegister();
    builder.Emit(PlumeVmOp::ExecIndex, {a});
    builder.Emit(PlumeVmOp::AddI, {a, b, a});
    builder.Emit(PlumeVmOp::Done, {});
    const LoadOutcome outcome = TryLoadBuilt(builder);
    CHECK(Rejected(outcome, PlumeVmLoadError::ReadBeforeWrite));
    CHECK(outcome.rejection.offset == 4);

    // 외부 함수 입력도 쓰기 전 읽기를 본다.
    PlumeVmProgramBuilder external;
    const uint16 function = external.AddExternal(0, "Read", 1, 0);
    external.AddRegister();
    external.Emit(PlumeVmOp::ExternalFuncCall, {function, 0});
    external.Emit(PlumeVmOp::Done, {});
    CHECK(Rejected(TryLoadBuilt(external), PlumeVmLoadError::ReadBeforeWrite));
}

TEST(PlumeVm_VerifierRejectsOutputRules) {
    const PlumeVmDataSetLayout layout{{0, 1, 0}, {0, 2, 0}};
    {
        // acquireindex 없이 출력.
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, builder.LiteralInt(1)});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOutputOrder));
    }

    {
        // acquireindex가 둘이다.
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        const uint16 keep = builder.LiteralInt(-1);
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, keep});
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, keep});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOutputOrder));
    }

    {
        // update_id가 acquireindex보다 앞이다.
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        const uint16 id = builder.LiteralInt(3);
        builder.Emit(PlumeVmOp::UpdateId, {dataSet, id});
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadOutputOrder));
    }

    {
        // 같은 component 출력이 둘이다(다른 component는 된다).
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        const uint16 value = builder.LiteralInt(1);
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
        builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, value});
        builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 1, value});
        builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, value});
        builder.Emit(PlumeVmOp::Done, {});
        const LoadOutcome outcome = TryLoadBuilt(builder);
        CHECK(Rejected(outcome, PlumeVmLoadError::DuplicateOutput));
        CHECK(outcome.rejection.offset == 11);
    }

    {
        // update_id가 둘이다.
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        const uint16 id = builder.LiteralInt(3);
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
        builder.Emit(PlumeVmOp::UpdateId, {dataSet, id});
        builder.Emit(PlumeVmOp::UpdateId, {dataSet, id});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::DuplicateOutput));
    }

    {
        // acquire_id가 둘이다.
        PlumeVmProgramBuilder builder;
        const uint16 dataSet = builder.AddDataSet(layout);
        const uint16 first = builder.AddRegisters(2);
        builder.Emit(PlumeVmOp::AcquireId, {dataSet, first, static_cast<uint16>(first + 1)});
        builder.Emit(PlumeVmOp::AcquireId, {dataSet, first, static_cast<uint16>(first + 1)});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::DuplicateOutput));
    }
}

TEST(PlumeVm_VerifierRejectsStatScopes) {
    {
        PlumeVmProgramBuilder builder;
        builder.AddStatScope("A");
        builder.Emit(PlumeVmOp::ExitStatScope, {});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadStatScope));
    }

    {
        PlumeVmProgramBuilder builder;
        const uint16 scope = builder.AddStatScope("A");
        builder.Emit(PlumeVmOp::EnterStatScope, {scope});
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadStatScope));
    }

    {
        // 깊이 상한 32는 되고 33은 안 된다.
        for (uint32 depth : {PlumeVmMaxStatDepth, PlumeVmMaxStatDepth + 1}) {
            PlumeVmProgramBuilder builder;
            const uint16 scope = builder.AddStatScope("Nested");
            for (uint32 level = 0; level < depth; ++level) {
                builder.Emit(PlumeVmOp::EnterStatScope, {scope});
            }

            for (uint32 level = 0; level < depth; ++level) {
                builder.Emit(PlumeVmOp::ExitStatScope, {});
            }

            builder.Emit(PlumeVmOp::Done, {});
            const LoadOutcome outcome = TryLoadBuilt(builder);
            if (depth == PlumeVmMaxStatDepth) {
                CHECK(outcome.loaded);
            } else {
                CHECK(Rejected(outcome, PlumeVmLoadError::BadStatScope));
            }
        }
    }

    {
        // 빈 scope 이름.
        PlumeVmProgramBuilder builder;
        builder.AddStatScope("");
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadStatScope));
    }
}

TEST(PlumeVm_VerifierRejectsExternalDeclarations) {
    {
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, "", 0, 0);
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadExternal));
    }

    {
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, StringView("\xFF\xFE", 2), 0, 0);
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadExternal));
    }

    {
        // 정의되지 않은 flag bit(RequiresSerial·Pure·UsesRandomCounter 밖).
        constexpr uint8 UnknownFlag = 0x08;
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, "Flags", 0, 0, UnknownFlag);
        builder.Emit(PlumeVmOp::Done, {});
        CHECK(Rejected(TryLoadBuilt(builder), PlumeVmLoadError::BadExternal));
    }

    {
        // 순수 표지는 받는다(실행은 보지 않는다 — 직렬 실행 아님).
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, "Pure", 0, 0, PlumeVmExternalPure);
        builder.Emit(PlumeVmOp::Done, {});
        const Array<uint8> bytes = Assemble(builder);
        PlumeVmProgram program;
        PlumeVmLoadRejection rejection;
        REQUIRE(static_cast<bool>(PlumeVmProgram::Load(bytes.View(), program, rejection)));
        CHECK(!program.RequiresSerial());
        CHECK(!program.UsesRandomCounter());
    }

    {
        // 행 난수 카운터 표지는 받고 프로그램이 카운터를 쓴다고 알린다(9.20.6절).
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, "Counter", 0, 0, PlumeVmExternalUsesRandomCounter);
        builder.Emit(PlumeVmOp::Done, {});
        const Array<uint8> bytes = Assemble(builder);
        PlumeVmProgram program;
        PlumeVmLoadRejection rejection;
        REQUIRE(static_cast<bool>(PlumeVmProgram::Load(bytes.View(), program, rejection)));
        CHECK(program.UsesRandomCounter());
        CHECK(!program.RequiresSerial());
    }

    {
        // 예약 byte가 0이 아니다(외부 함수 항목: u16 slot, u16 길이, 이름, u8 × 4 — 마지막이 예약).
        PlumeVmProgramBuilder builder;
        builder.AddExternal(0, "R", 0, 0);
        builder.Emit(PlumeVmOp::Done, {});
        Array<uint8> bytes = Assemble(builder);
        const usize reservedAt = 32 + 2 + 2 + 1 + 3;
        bytes[reservedAt] = 1;
        const LoadOutcome outcome = TryLoad(bytes.View());
        CHECK(Rejected(outcome, PlumeVmLoadError::BadExternal));
        CHECK(outcome.rejection.offset == 32);
    }
}

TEST(PlumeVm_BuilderReportsCapacity) {
    // 0x3FFF는 표지가 버림 피연산자(0xFFFF)와 같아져 쓸 수 없다.
    for (const uint16 index : {uint16{0x3FFF}, uint16{0x4000}}) {
        PlumeVmProgramBuilder builder;
        builder.Uniform(index);
        Array<uint8> bytes(TestAllocator());
        const auto finished = builder.Finish(bytes);
        REQUIRE(!finished);
        CHECK(finished.Error() == ErrorCode::CapacityExceeded);
    }

    {
        PlumeVmProgramBuilder builder;
        builder.AddRegisters(0x3FFF);
        builder.AddRegister();
        Array<uint8> bytes(TestAllocator());
        const auto finished = builder.Finish(bytes);
        REQUIRE(!finished);
        CHECK(finished.Error() == ErrorCode::CapacityExceeded);
    }
}

} // namespace plume_vm_program_tests_file
