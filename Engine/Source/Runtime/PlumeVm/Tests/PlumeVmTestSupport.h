#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// Plume VM 시험 공용 도움 함수다(Docs/Design/Plume/22-Testing.ko.md VM 줄). 값을 돌려주는 도움
// 함수는 준비 실패(할당·조립·로드)를 platform::Fatal로 알린다(시험 대상 단언은 호출한 TEST가 한다).
namespace rocks::plume_vm_test {

inline Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

inline void Need(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

// 조립기 결과를 읽어 검증한다.
inline PlumeVmProgram LoadBuilt(const PlumeVmProgramBuilder& builder) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(builder.Finish(bytes)), "Plume VM test program was not assembled");
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(PlumeVmProgram::Load(bytes.View(), program, rejection)),
         "Plume VM test program was rejected");
    return program;
}

// 읽기 결과다(음성 시험).
struct LoadOutcome {
    bool loaded = false;
    bool emptyOnFailure = true;
    ErrorCode error = ErrorCode::None;
    PlumeVmLoadRejection rejection;
};

inline LoadOutcome TryLoad(Span<const uint8> bytes) noexcept {
    PlumeVmProgram program;
    LoadOutcome outcome;
    const auto loaded = PlumeVmProgram::Load(bytes, program, outcome.rejection);
    outcome.loaded = static_cast<bool>(loaded);
    outcome.error = loaded ? ErrorCode::None : loaded.Error();
    outcome.emptyOnFailure = outcome.loaded || program.IsEmpty();
    return outcome;
}

inline Array<uint8> Assemble(const PlumeVmProgramBuilder& builder) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(builder.Finish(bytes)), "Plume VM test program was not assembled");
    return bytes;
}

inline LoadOutcome TryLoadBuilt(const PlumeVmProgramBuilder& builder) noexcept {
    const Array<uint8> bytes = Assemble(builder);
    return TryLoad(bytes.View());
}

inline bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

inline uint32 FloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

inline float BitsFloat(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

inline bool IsNaNBits(uint32 bits) noexcept {
    return (bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu) != 0;
}

// 이 장치의 시험 폭 목록이다(Scalar·Four는 항상, Eight는 AVX2가 있을 때).
inline Array<PlumeVmWidth> TestWidths() noexcept {
    Array<PlumeVmWidth> widths(TestAllocator());
    for (const PlumeVmWidth width :
         {PlumeVmWidth::Scalar, PlumeVmWidth::Four, PlumeVmWidth::Eight}) {
        if (IsPlumeVmWidthSupported(width)) {
            Need(static_cast<bool>(widths.TryPushBack(width)), "width list allocation failed");
        }
    }

    return widths;
}

// 계산 명령 하나(op)를 입력 열 inputs(32 bit slot, 같은 행 수)에 실행해 출력 slot을 돌려준다.
// 입력은 int32 열로 넣고 출력도 int32 열로 받는다(bit 그대로).
inline Array<uint32> EvaluateOp(PlumeVmOp op, Span<const Array<uint32>* const> inputs,
                                PlumeVmWidth width, uint32 seed = 0,
                                uint32 chunkRows = 128) noexcept {
    const uint16 inputCount = static_cast<uint16>(inputs.Size());
    const int32 rows = static_cast<int32>(inputs[0]->Size());
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, inputCount, 0}, {0, 1, 0}});
    Array<uint16> words(TestAllocator());
    for (uint16 input = 0; input < inputCount; ++input) {
        const uint16 reg = builder.AddRegister();
        builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, input, reg});
        Need(static_cast<bool>(words.TryPushBack(reg)), "operand list allocation failed");
    }

    const uint16 out = builder.AddRegister();
    Need(static_cast<bool>(words.TryPushBack(out)), "operand list allocation failed");
    builder.Emit(op, words.View());
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, out});
    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);

    Array<const int32*> columns(TestAllocator());
    for (const Array<uint32>* input : inputs) {
        Need(input->Size() == static_cast<usize>(rows), "input columns differ in length");
        Need(static_cast<bool>(columns.TryPushBack(reinterpret_cast<const int32*>(input->Data()))),
             "column list allocation failed");
    }

    Array<uint32> result(TestAllocator());
    Need(static_cast<bool>(result.TryResize(static_cast<usize>(rows))), "result allocation failed");
    int32* outputColumns[] = {reinterpret_cast<int32*>(result.Data())};
    PlumeVmDataSetBinding binding;
    binding.inputInt32 = columns.View();
    binding.inputRowCount = rows;
    binding.outputInt32 = outputColumns;
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.randomSeed = seed;
    args.options.width = width;
    args.options.chunkRows = chunkRows;
    const auto report = ExecutePlumeVm(program, args);
    Need(static_cast<bool>(report) && report.Value().outputCount[0] == rows,
         "Plume VM op evaluation failed");
    return result;
}

// EvaluateOp(op, {&a, &b}, width)처럼 열 목록을 중괄호로 받는다.
template <usize Count>
Array<uint32> EvaluateOp(PlumeVmOp op, const Array<uint32>* const (&inputs)[Count],
                         PlumeVmWidth width, uint32 seed = 0, uint32 chunkRows = 128) noexcept {
    return EvaluateOp(op, Span<const Array<uint32>* const>(inputs, Count), width, seed, chunkRows);
}

// 결정적 시험 입력 생성기(xorshift32)다.
struct TestRandom {
    uint32 state = 0x12345678u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    // [low, high) 균등 float다.
    float Uniform(float low, float high) noexcept {
        const float unit = static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f);
        return low + (high - low) * unit;
    }
};

// 64-bit FNV-1a다(출력 bit 열 digest).
inline constexpr uint64 FnvOffset = 0xCBF29CE484222325ull;

inline uint64 Fnv(uint64 hash, uint32 value) noexcept {
    for (int byte = 0; byte < 4; ++byte) {
        hash ^= (value >> (byte * 8)) & 0xFFu;
        hash *= 0x100000001B3ull;
    }

    return hash;
}

} // namespace rocks::plume_vm_test
