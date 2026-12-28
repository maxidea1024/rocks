#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// MS4a 런타임 평가 시험이다(Docs/Design/MaterialSystem 9.4절 MS4a — UE preshader 연산 의미).
using namespace rocks;
using namespace rocks::material;

namespace material_runtime_tests_file {

using platform::PlatformMath;

// UE GetSafeDivisor 경계(UE_DELTA)다.
constexpr float Delta = 0.00001f;

uint64 FloatBits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

// double 결과를 float로 한 번 반올림한 값이다(평가기의 Float 명령 규칙).
float Rounded(double value) noexcept {
    return static_cast<float>(value);
}

uint64 DoubleBits(double value) noexcept {
    uint64 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

MaterialConstantInstruction Constant(std::initializer_list<float> values) noexcept {
    MaterialConstantInstruction instruction;
    instruction.op = MaterialConstantOp::Constant;
    instruction.components = static_cast<uint8>(values.size());
    usize index = 0;
    for (float value : values) {
        instruction.immediates[index++] = FloatBits(value);
    }

    return instruction;
}

MaterialConstantInstruction DoubleConstant(double value) noexcept {
    MaterialConstantInstruction instruction;
    instruction.op = MaterialConstantOp::Constant;
    instruction.scalar = MaterialConstantScalar::Double;
    instruction.components = 1;
    instruction.immediates[0] = DoubleBits(value);
    return instruction;
}

MaterialConstantInstruction
Op(MaterialConstantOp op, uint8 components, std::initializer_list<uint32> operands,
   MaterialConstantScalar scalar = MaterialConstantScalar::Float) noexcept {
    MaterialConstantInstruction instruction;
    instruction.op = op;
    instruction.scalar = scalar;
    instruction.components = components;
    instruction.operandCount = static_cast<uint8>(operands.size());
    usize index = 0;
    for (uint32 operand : operands) {
        instruction.operands[index++] = operand;
    }

    return instruction;
}

// 명령 끝 값을 float4 0번 칸부터 내보내는 artifact를 만든다(slot 하나).
struct Program {
    explicit Program(Allocator& allocator) noexcept : artifact(allocator), floats(allocator) {
    }

    bool Add(const MaterialConstantInstruction& instruction) noexcept {
        return artifact.program.TryPushBack(instruction).IsOk();
    }

    bool Export(uint32 instruction, uint8 components, uint32 vector = 0,
                MaterialConstantSlotKind kind = MaterialConstantSlotKind::Value,
                uint8 firstComponent = 0) noexcept {
        MaterialConstantSlot slot;
        slot.kind = kind;
        slot.vector = vector;
        slot.firstComponent = firstComponent;
        slot.components = components;
        slot.instruction = instruction;
        if (artifact.floatVectors < vector + 1) {
            artifact.floatVectors = vector + 1;
        }

        return artifact.constants.TryPushBack(slot).IsOk();
    }

    Result<void> Run(Allocator& allocator, const MaterialConstantInputs& inputs = {}) noexcept {
        MaterialConstantWorkspace workspace(allocator);
        return Run(workspace, inputs);
    }

    Result<void> Run(MaterialConstantWorkspace& workspace,
                     const MaterialConstantInputs& inputs = {}) noexcept {
        if (auto resized = floats.TryResize(static_cast<usize>(artifact.floatVectors) * 4);
            !resized) {
            return resized;
        }

        return EvaluateMaterialConstants(artifact, inputs, workspace,
                                         Span<float>(floats.Data(), floats.Size()));
    }

    MaterialArtifact artifact;
    Array<float> floats;
};

// 단항 연산 하나의 결과다(스칼라 하나).
float RunUnary(MaterialConstantOp op, float value) noexcept {
    SystemAllocator allocator;
    Program program(allocator);
    CHECK(program.Add(Constant({value})));
    CHECK(program.Add(Op(op, 1, {0})));
    CHECK(program.Export(1, 1));
    if (!program.Run(allocator)) {
        CHECK(false);
        return 0.0f;
    }

    return program.floats[0];
}

// Double 값을 tile·offset float 두 칸으로 나눴다가 다시 합친 값이다(평가기와 같은 분할).
double ThroughTileOffset(double value) noexcept {
    const double tile = PlatformMath::Floor(value / MaterialDoubleTileSize + 0.5);
    return static_cast<double>(static_cast<float>(tile)) * MaterialDoubleTileSize +
           static_cast<double>(static_cast<float>(value - tile * MaterialDoubleTileSize));
}

double RunDoubleBinary(MaterialConstantOp op, double left, double right) noexcept {
    SystemAllocator allocator;
    Program program(allocator);
    CHECK(program.Add(DoubleConstant(left)));
    CHECK(program.Add(DoubleConstant(right)));
    CHECK(program.Add(Op(op, 1, {0, 1}, MaterialConstantScalar::Double)));
    // Double 값을 그대로 보려고 Convert로 float를 거치지 않고 tile·offset으로 내보낸다.
    CHECK(program.Export(2, 1, 0, MaterialConstantSlotKind::DoubleTile));
    CHECK(program.Export(2, 1, 0, MaterialConstantSlotKind::DoubleOffset, 1));
    if (!program.Run(allocator)) {
        CHECK(false);
        return 0.0;
    }

    return static_cast<double>(program.floats[0]) * MaterialDoubleTileSize +
           static_cast<double>(program.floats[1]);
}

float RunClamp(float value, float low, float high) noexcept {
    SystemAllocator allocator;
    Program program(allocator);
    CHECK(program.Add(Constant({value})));
    CHECK(program.Add(Constant({low})));
    CHECK(program.Add(Constant({high})));
    CHECK(program.Add(Op(MaterialConstantOp::Clamp, 1, {0, 1, 2})));
    CHECK(program.Export(3, 1));
    if (!program.Run(allocator)) {
        CHECK(false);
        return 0.0f;
    }

    return program.floats[0];
}

float RunBinary(MaterialConstantOp op, float left, float right) noexcept {
    SystemAllocator allocator;
    Program program(allocator);
    CHECK(program.Add(Constant({left})));
    CHECK(program.Add(Constant({right})));
    CHECK(program.Add(Op(op, 1, {0, 1})));
    CHECK(program.Export(2, 1));
    if (!program.Run(allocator)) {
        CHECK(false);
        return 0.0f;
    }

    return program.floats[0];
}

// 연산 의미가 UE preshader와 같다(안전 제수·Fmod·Round·Sign·Frac·Saturate·Log10).
TEST(MaterialRuntime_OperationsMatchUnreal) {
    CHECK(RunBinary(MaterialConstantOp::Divide, 3.0f, 0.0f) == 3.0f / Delta);
    CHECK(RunBinary(MaterialConstantOp::Divide, 3.0f, -0.000001f) == 3.0f / -Delta);
    CHECK(RunBinary(MaterialConstantOp::Divide, 3.0f, 2.0f) == 1.5f);
    CHECK(RunUnary(MaterialConstantOp::Reciprocal, 0.0f) == 1.0f / Delta);
    CHECK(RunBinary(MaterialConstantOp::Fmod, 5.5f, 2.0f) == 1.5f);
    CHECK(RunBinary(MaterialConstantOp::Fmod, -5.5f, 2.0f) == -1.5f);
    CHECK(RunBinary(MaterialConstantOp::Modulo, 5.0f, 0.0f) ==
          Rounded(deterministic::Fmod(5.0, static_cast<double>(Delta))));
    CHECK(RunUnary(MaterialConstantOp::Round, -2.5f) == -2.0f);
    CHECK(RunUnary(MaterialConstantOp::Round, 2.5f) == 3.0f);
    CHECK(RunUnary(MaterialConstantOp::Sign, 0.0f) == 0.0f);
    CHECK(RunUnary(MaterialConstantOp::Sign, -3.0f) == -1.0f);
    CHECK(RunUnary(MaterialConstantOp::Frac, -1.25f) == 0.75f);
    CHECK(RunUnary(MaterialConstantOp::Saturate, 1.5f) == 1.0f);
    CHECK(RunUnary(MaterialConstantOp::Saturate, -0.5f) == 0.0f);
    CHECK(RunUnary(MaterialConstantOp::Truncate, -1.75f) == -1.0f);
    CHECK(RunUnary(MaterialConstantOp::Negate, 2.0f) == -2.0f);
    CHECK(RunUnary(MaterialConstantOp::Exponential2, 3.0f) == 8.0f);
    CHECK(RunUnary(MaterialConstantOp::Logarithm10, 100.0f) ==
          Rounded(deterministic::Log(100.0)) * (1.0f / Rounded(deterministic::Log(10.0))));
    CHECK(RunBinary(MaterialConstantOp::Min, 2.0f, -1.0f) == -1.0f);
    CHECK(RunBinary(MaterialConstantOp::ATan2, 1.0f, 1.0f) ==
          Rounded(deterministic::Atan2(1.0, 1.0)));
    // UE FMath: Asin·Acos는 [−1, 1]로 자른다, Log2 = ln(x) × 1.4426950f, Exp2 = pow(2, x).
    CHECK(RunUnary(MaterialConstantOp::ASin, 2.0f) == Rounded(deterministic::Asin(1.0)));
    CHECK(RunUnary(MaterialConstantOp::ACos, -3.0f) == Rounded(deterministic::Acos(-1.0)));
    CHECK(RunUnary(MaterialConstantOp::Logarithm2, 8.0f) ==
          Rounded(deterministic::Log(8.0)) * 1.4426950f);
    CHECK(RunUnary(MaterialConstantOp::Exponential2, 0.5f) ==
          Rounded(deterministic::Pow(2.0, 0.5)));
    // preshader Clamp = min(max(x, lo), hi): lo > hi면 hi다.
    CHECK(RunClamp(0.0f, 2.0f, 1.0f) == 1.0f);
    CHECK(RunClamp(5.0f, 0.0f, 1.0f) == 1.0f);
    // Double 경로: 안전 제수는 float UE_DELTA를 그대로 쓴다.
    CHECK(RunDoubleBinary(MaterialConstantOp::Divide, 3.0, 0.0) ==
          ThroughTileOffset(3.0 / static_cast<double>(Delta)));
    CHECK(RunDoubleBinary(MaterialConstantOp::Min, 2.0, -1.0) == -1.0);
    CHECK(RunDoubleBinary(MaterialConstantOp::Fmod, 5.5, 2.0) == 1.5);
}

// 초월 함수는 DeterministicMath 값을 float로 한 번 반올림한 값이다(CRT에 기대지 않는다 — 9.4절
// "결정성"). NaN은 고정 bit로 나온다.
TEST(MaterialRuntime_DeterministicFunctions) {
    const struct {
        MaterialConstantOp op;
        double (*function)(double) noexcept;
    } unary[] = {{MaterialConstantOp::Sin, deterministic::Sin},
                 {MaterialConstantOp::Cos, deterministic::Cos},
                 {MaterialConstantOp::Tan, deterministic::Tan},
                 {MaterialConstantOp::ASin, deterministic::Asin},
                 {MaterialConstantOp::ACos, deterministic::Acos},
                 {MaterialConstantOp::ATan, deterministic::Atan},
                 {MaterialConstantOp::Exponential, deterministic::Exp},
                 {MaterialConstantOp::Logarithm, deterministic::Log}};
    const float inputs[] = {0.0f, 0.1f, 0.3f, 0.7f, 0.95f};
    for (const auto& item : unary) {
        for (const float input : inputs) {
            CHECK(FloatBits(RunUnary(item.op, input)) ==
                  FloatBits(Rounded(item.function(static_cast<double>(input)))));
        }
    }

    // Double 명령은 double 결과를 그대로 쓴다.
    CHECK(RunDoubleBinary(MaterialConstantOp::ATan2, 3.0, -2.0) ==
          ThroughTileOffset(deterministic::Atan2(3.0, -2.0)));

    constexpr uint64 CanonicalNan = 0x7FC00000u;
    CHECK(FloatBits(RunUnary(MaterialConstantOp::Sqrt, -1.0f)) == CanonicalNan);
    CHECK(FloatBits(RunUnary(MaterialConstantOp::Logarithm, -1.0f)) == CanonicalNan);
    constexpr uint32 InfinityBits = 0x7F800000u;
    float infinity = 0.0f;
    platform::MemoryCopy(&infinity, &InfinityBits, sizeof(infinity));
    CHECK(FloatBits(RunBinary(MaterialConstantOp::Subtract, infinity, infinity)) == CanonicalNan);
    CHECK(FloatBits(RunBinary(MaterialConstantOp::Multiply, 0.0f, -infinity)) == CanonicalNan);
}

// 벡터 연산: 1성분 넓히기, swizzle, append, dot·cross·length, 0 벡터 normalize, clamp.
TEST(MaterialRuntime_VectorOperations) {
    SystemAllocator allocator;
    Program program(allocator);
    REQUIRE(program.Add(Constant({1.0f, 2.0f, 3.0f})));                            // 0
    REQUIRE(program.Add(Constant({10.0f})));                                       // 1
    REQUIRE(program.Add(Op(MaterialConstantOp::Add, 3, {0, 1})));                  // 2 (11,12,13)
    MaterialConstantInstruction swizzle = Op(MaterialConstantOp::Swizzle, 3, {0}); // 3 (3,2,1)
    swizzle.immediates[0] =
        2 | (1 << MaterialConstantSwizzleBits) | (0 << (2 * MaterialConstantSwizzleBits));
    REQUIRE(program.Add(swizzle));
    REQUIRE(program.Add(Op(MaterialConstantOp::Dot, 1, {0, 3})));        // 4 (10)
    REQUIRE(program.Add(Op(MaterialConstantOp::Cross, 3, {0, 3})));      // 5
    REQUIRE(program.Add(Constant({0.0f, 0.0f, 0.0f})));                  // 6
    REQUIRE(program.Add(Op(MaterialConstantOp::Normalize, 3, {6})));     // 7 (0,0,0)
    REQUIRE(program.Add(Op(MaterialConstantOp::Append, 4, {0, 1})));     // 8 (1,2,3,10)
    REQUIRE(program.Add(Constant({3.0f, 4.0f})));                        // 9
    REQUIRE(program.Add(Op(MaterialConstantOp::Length, 1, {9})));        // 10 (5)
    REQUIRE(program.Add(Constant({0.0f})));                              // 11
    REQUIRE(program.Add(Constant({2.5f})));                              // 12
    REQUIRE(program.Add(Op(MaterialConstantOp::Clamp, 3, {0, 11, 12}))); // 13 (1,2,2.5)
    REQUIRE(program.Add(Op(MaterialConstantOp::Splat, 2, {1})));         // 14 (10,10)
    REQUIRE(program.Add(Op(MaterialConstantOp::Convert, 2, {14},
                           MaterialConstantScalar::Double))); // 15 (10,10)
    REQUIRE(program.Export(2, 3, 0));
    REQUIRE(program.Export(3, 3, 1));
    REQUIRE(program.Export(4, 1, 2));
    REQUIRE(program.Export(5, 3, 3));
    REQUIRE(program.Export(7, 3, 4));
    REQUIRE(program.Export(8, 4, 5));
    REQUIRE(program.Export(10, 1, 6));
    REQUIRE(program.Export(13, 3, 7));
    // 한 float4에 slot 둘: Splat 2성분을 8번 float4의 2·3번 칸에.
    REQUIRE(program.Export(14, 2, 8, MaterialConstantSlotKind::Value, 2));
    REQUIRE(program.Export(15, 1, 8, MaterialConstantSlotKind::Value, 0));
    REQUIRE(program.Run(allocator));
    const float* f = program.floats.Data();
    CHECK(f[0] == 11.0f && f[1] == 12.0f && f[2] == 13.0f && f[3] == 0.0f);
    CHECK(f[4] == 3.0f && f[5] == 2.0f && f[6] == 1.0f);
    CHECK(f[8] == 10.0f);
    // (1,2,3) × (3,2,1) = (2·1 − 3·2, 3·3 − 1·1, 1·2 − 2·3) = (−4, 8, −4).
    CHECK(f[12] == -4.0f && f[13] == 8.0f && f[14] == -4.0f);
    CHECK(f[16] == 0.0f && f[17] == 0.0f && f[18] == 0.0f);
    CHECK(f[20] == 1.0f && f[21] == 2.0f && f[22] == 3.0f && f[23] == 10.0f);
    CHECK(f[24] == 5.0f);
    CHECK(f[28] == 1.0f && f[29] == 2.0f && f[30] == 2.5f);
    CHECK(f[32] == 10.0f && f[33] == 0.0f && f[34] == 10.0f && f[35] == 10.0f);

    // 같은 workspace로 작은 프로그램을 다시 돌린다(재사용 — 앞 값이 새지 않는다).
    MaterialConstantWorkspace workspace(allocator);
    REQUIRE(program.Run(workspace));
    Program small(allocator);
    REQUIRE(small.Add(Constant({4.0f})));
    REQUIRE(small.Add(Op(MaterialConstantOp::Negate, 1, {0})));
    REQUIRE(small.Export(1, 1));
    REQUIRE(small.Run(workspace));
    CHECK(small.floats[0] == -4.0f && small.floats[1] == 0.0f);
}

// 파라미터·텍스처 크기·Double tile·offset 칸이다.
TEST(MaterialRuntime_ParametersTexturesAndDoubles) {
    SystemAllocator allocator;
    Array<MaterialParameterInfo> parameters(allocator);
    for (usize index = 0; index < 2; ++index) {
        MaterialParameterInfo info(allocator);
        info.defaults[0] = 0.25 + static_cast<double>(index);
        info.defaults[1] = 7.0;
        REQUIRE(parameters.TryPushBack(Move(info)));
    }

    Program program(allocator);
    REQUIRE(program.artifact.parameters.TryPushBack(1u));
    MaterialConstantInstruction parameter = Op(MaterialConstantOp::Parameter, 2, {});
    parameter.immediates[MaterialConstantTableImmediate] = 0;
    REQUIRE(program.Add(parameter)); // 0 (1.25, 7)
    MaterialConstantInstruction texture = Op(MaterialConstantOp::Texture, 0, {});
    texture.scalar = MaterialConstantScalar::Texture;
    texture.immediates[MaterialConstantTableImmediate] = 0;
    REQUIRE(program.Add(texture));                                                   // 1
    REQUIRE(program.Add(Op(MaterialConstantOp::TextureSize, 2, {1})));               // 2 (256,128)
    MaterialConstantInstruction texel = Op(MaterialConstantOp::TextureSize, 3, {1}); // 3
    texel.immediates[0] = MaterialTextureSizeTexel;
    REQUIRE(program.Add(texel));
    MaterialConstantInstruction missing = texture;
    missing.immediates[MaterialConstantTableImmediate] = 1;
    REQUIRE(program.Add(missing));                                     // 4
    REQUIRE(program.Add(Op(MaterialConstantOp::TextureSize, 2, {4}))); // 5 (0,0)
    const double far = 3.0 * MaterialDoubleTileSize + 5.5;
    REQUIRE(program.Add(DoubleConstant(far)));                           // 6
    REQUIRE(program.Add(DoubleConstant(-0.5 * MaterialDoubleTileSize))); // 7
    REQUIRE(program.Add(DoubleConstant(0.5 * MaterialDoubleTileSize)));  // 8
    REQUIRE(program.Export(0, 2, 0));
    REQUIRE(program.Export(2, 2, 1));
    REQUIRE(program.Export(3, 3, 2));
    REQUIRE(program.Export(5, 2, 3));
    REQUIRE(program.Export(6, 1, 4, MaterialConstantSlotKind::DoubleTile));
    REQUIRE(program.Export(6, 1, 5, MaterialConstantSlotKind::DoubleOffset));
    REQUIRE(program.Export(7, 1, 6, MaterialConstantSlotKind::DoubleTile));
    REQUIRE(program.Export(7, 1, 7, MaterialConstantSlotKind::DoubleOffset));
    REQUIRE(program.Export(8, 1, 8, MaterialConstantSlotKind::DoubleTile));
    REQUIRE(program.Export(8, 1, 9, MaterialConstantSlotKind::DoubleOffset));
    REQUIRE(program.artifact.textures.TryPushBack(MaterialTextureSlot{}));
    REQUIRE(program.artifact.textures.TryPushBack(MaterialTextureSlot{}));
    const MaterialTextureExtent extents[] = {{256, 128, 0}, {0, 0, 0}};
    REQUIRE(program.Run(allocator,
                        {parameters.View(), Span<const MaterialTextureExtent>(extents), {}, 0}));
    const float* f = program.floats.Data();
    CHECK(f[0] == 1.25f && f[1] == 7.0f);
    CHECK(f[4] == 256.0f && f[5] == 128.0f);
    CHECK(f[8] == 1.0f / 256.0f && f[9] == 1.0f / 128.0f && f[10] == 0.0f);
    CHECK(f[12] == 0.0f && f[13] == 0.0f);
    CHECK(f[16] == 3.0f && f[20] == 5.5f);
    // −크기/2: floor(−0.5 + 0.5) = 0이라 tile 0, offset −크기/2.
    CHECK(f[24] == 0.0f && f[28] == static_cast<float>(-0.5 * MaterialDoubleTileSize));
    // +크기/2: floor(0.5 + 0.5) = 1이라 tile 1, offset −크기/2.
    CHECK(f[32] == 1.0f && f[36] == static_cast<float>(-0.5 * MaterialDoubleTileSize));

    // 텍스처 크기 수가 slot 수와 다르면 InvalidArgument다(조용히 0으로 보지 않는다).
    CHECK(program
              .Run(allocator,
                   {parameters.View(), Span<const MaterialTextureExtent>(extents, 1), {}, 0})
              .Error() == ErrorCode::InvalidArgument);

    // 같은 입력이면 같은 byte다.
    Array<float> first(allocator);
    REQUIRE(first.TryAppend(program.floats.View()));
    REQUIRE(program.Run(allocator,
                        {parameters.View(), Span<const MaterialTextureExtent>(extents), {}, 0}));
    CHECK(platform::MemoryCompare(first.Data(), program.floats.Data(),
                                  first.Size() * sizeof(float)) == 0);
}

// SubsurfaceProfile 명령은 주인 profile 번호의 행 / 255이고, 기본 표지는 기본
// 행이다(Renderer 32.6.5절). 번호가 입력 행 표 밖이면 입력 부족(InvalidArgument)이다.
TEST(MaterialRuntime_EvaluatesSubsurfaceProfileRows) {
    SystemAllocator allocator;
    Program program(allocator);
    MaterialConstantInstruction owned = Op(MaterialConstantOp::SubsurfaceProfile, 1, {});
    owned.immediates[MaterialConstantTableImmediate] = 1;
    REQUIRE(program.Add(owned)); // 0
    MaterialConstantInstruction fallback = Op(MaterialConstantOp::SubsurfaceProfile, 1, {});
    fallback.immediates[MaterialConstantTableImmediate] = DefaultSubsurfaceProfileReference;
    REQUIRE(program.Add(fallback)); // 1
    REQUIRE(program.Export(0, 1, 0, MaterialConstantSlotKind::Value, 0));
    REQUIRE(program.Export(1, 1, 0, MaterialConstantSlotKind::Value, 1));
    const uint32 rows[] = {3, 17};
    REQUIRE(program.Run(allocator, {{}, {}, Span<const uint32>(rows), 5}));
    CHECK(program.floats[0] == 17.0f / SubsurfaceProfileRowDivisor);
    CHECK(program.floats[1] == 5.0f / SubsurfaceProfileRowDivisor);
    CHECK(program.Run(allocator, {{}, {}, Span<const uint32>(rows, 1), 5}).Error() ==
          ErrorCode::InvalidArgument);

    // 기본 표지만 있으면 행 표가 없어도 된다(override 행이 기본 행 자리에 온다).
    Program defaults(allocator);
    REQUIRE(defaults.Add(fallback));
    REQUIRE(defaults.Export(0, 1));
    REQUIRE(defaults.Run(allocator, {{}, {}, {}, 9}));
    CHECK(defaults.floats[0] == 9.0f / SubsurfaceProfileRowDivisor);
}

// ToonProfile 명령은 주인 toon profile 번호의 행 / 255이고 기본 표지는 0번 행이다(ToonShading
// 4.2절). subsurface profile 행과 섞이지 않는다. 번호가 입력 행 표 밖이면 InvalidArgument다.
TEST(MaterialRuntime_EvaluatesToonProfileRows) {
    SystemAllocator allocator;
    Program program(allocator);
    MaterialConstantInstruction owned = Op(MaterialConstantOp::ToonProfile, 1, {});
    owned.immediates[MaterialConstantTableImmediate] = 1;
    REQUIRE(program.Add(owned)); // 0
    MaterialConstantInstruction fallback = Op(MaterialConstantOp::ToonProfile, 1, {});
    fallback.immediates[MaterialConstantTableImmediate] = DefaultToonProfileReference;
    REQUIRE(program.Add(fallback)); // 1
    REQUIRE(program.Export(0, 1, 0, MaterialConstantSlotKind::Value, 0));
    REQUIRE(program.Export(1, 1, 0, MaterialConstantSlotKind::Value, 1));
    const uint32 subsurfaceRows[] = {40, 41};
    const uint32 toonRows[] = {3, 17};
    MaterialConstantInputs inputs;
    inputs.subsurfaceProfileRows = subsurfaceRows;
    inputs.defaultSubsurfaceProfileRow = 5;
    inputs.toonProfileRows = toonRows;
    REQUIRE(program.Run(allocator, inputs));
    CHECK(program.floats[0] == 17.0f / ToonProfileRowDivisor);
    CHECK(program.floats[1] == 0.0f);
    inputs.toonProfileRows = Span<const uint32>(toonRows, 1);
    CHECK(program.Run(allocator, inputs).Error() == ErrorCode::InvalidArgument);
}

// SpecularProfile 명령도 같은 규칙이고 자기 행 표만 본다(LayeredSurface 12.3절).
TEST(MaterialRuntime_EvaluatesSpecularProfileRows) {
    SystemAllocator allocator;
    Program program(allocator);
    MaterialConstantInstruction owned = Op(MaterialConstantOp::SpecularProfile, 1, {});
    owned.immediates[MaterialConstantTableImmediate] = 1;
    REQUIRE(program.Add(owned)); // 0
    MaterialConstantInstruction fallback = Op(MaterialConstantOp::SpecularProfile, 1, {});
    fallback.immediates[MaterialConstantTableImmediate] = DefaultSpecularProfileReference;
    REQUIRE(program.Add(fallback)); // 1
    REQUIRE(program.Export(0, 1, 0, MaterialConstantSlotKind::Value, 0));
    REQUIRE(program.Export(1, 1, 0, MaterialConstantSlotKind::Value, 1));
    const uint32 toonRows[] = {40, 41};
    const uint32 specularRows[] = {3, 17};
    MaterialConstantInputs inputs;
    inputs.toonProfileRows = toonRows;
    inputs.specularProfileRows = specularRows;
    REQUIRE(program.Run(allocator, inputs));
    CHECK(program.floats[0] == 17.0f / SpecularProfileRowDivisor);
    CHECK(program.floats[1] == 0.0f);
    inputs.specularProfileRows = Span<const uint32>(specularRows, 1);
    CHECK(program.Run(allocator, inputs).Error() == ErrorCode::InvalidArgument);
}

// 손상·잘못된 인자다.
TEST(MaterialRuntime_RejectsCorruptPrograms) {
    SystemAllocator allocator;
    {
        Program program(allocator);
        REQUIRE(program.Add(Op(MaterialConstantOp::Negate, 1, {0})));
        REQUIRE(program.Export(0, 1));
        CHECK(program.Run(allocator).Error() == ErrorCode::CorruptData);
    }

    {
        Program program(allocator);
        REQUIRE(program.Add(Constant({1.0f})));
        REQUIRE(program.Export(3, 1));
        CHECK(program.Run(allocator).Error() == ErrorCode::CorruptData);
    }

    {
        Program program(allocator);
        MaterialConstantInstruction parameter = Op(MaterialConstantOp::Parameter, 1, {});
        REQUIRE(program.Add(parameter));
        REQUIRE(program.Export(0, 1));
        CHECK(program.Run(allocator).Error() == ErrorCode::CorruptData);
    }

    // 명령 모양 위반: 성분 0·5, Texture 형이 아닌 Texture, Texture 형의 산술, 피연산자 수,
    // TextureSize 피연산자가 Texture가 아님, 모르는 TextureSize 모드.
    const auto corruptShape = [&](MaterialConstantInstruction bad) noexcept -> bool {
        Program program(allocator);
        if (!program.Add(Constant({1.0f})) || !program.Add(bad) || !program.Export(0, 1)) {
            return false;
        }

        return program.Run(allocator).Error() == ErrorCode::CorruptData;
    };
    CHECK(corruptShape(Op(MaterialConstantOp::Negate, 0, {0})));
    CHECK(corruptShape(Op(MaterialConstantOp::Negate, 5, {0})));
    CHECK(corruptShape(Op(MaterialConstantOp::Texture, 0, {})));
    CHECK(corruptShape(Op(MaterialConstantOp::Negate, 1, {0}, MaterialConstantScalar::Texture)));
    CHECK(corruptShape(Op(MaterialConstantOp::Add, 1, {0})));
    CHECK(corruptShape(Op(MaterialConstantOp::TextureSize, 2, {0})));
    // SubsurfaceProfile은 피연산자 없는 Float 스칼라다.
    CHECK(corruptShape(Op(MaterialConstantOp::SubsurfaceProfile, 2, {})));
    CHECK(corruptShape(Op(MaterialConstantOp::SubsurfaceProfile, 1, {0})));
    CHECK(corruptShape(
        Op(MaterialConstantOp::SubsurfaceProfile, 1, {}, MaterialConstantScalar::Double)));
    // ToonProfile도 같다.
    CHECK(corruptShape(Op(MaterialConstantOp::ToonProfile, 2, {})));
    CHECK(corruptShape(Op(MaterialConstantOp::ToonProfile, 1, {0})));
    CHECK(corruptShape(Op(MaterialConstantOp::SpecularProfile, 2, {})));
    CHECK(corruptShape(Op(MaterialConstantOp::SpecularProfile, 1, {0})));
    {
        // slot이 float4 밖으로 넘치거나 명령보다 많은 성분을 내면 손상이다.
        Program program(allocator);
        REQUIRE(program.Add(Constant({1.0f, 2.0f})));
        REQUIRE(program.Export(0, 2, 0, MaterialConstantSlotKind::Value, 3));
        CHECK(program.Run(allocator).Error() == ErrorCode::CorruptData);
        Program wide(allocator);
        REQUIRE(wide.Add(Constant({1.0f})));
        REQUIRE(wide.Export(0, 2));
        CHECK(wide.Run(allocator).Error() == ErrorCode::CorruptData);
    }

    {
        Program program(allocator);
        REQUIRE(program.Add(Constant({1.0f})));
        REQUIRE(program.Export(0, 1));
        MaterialConstantWorkspace workspace(allocator);
        float floats[3] = {};
        CHECK(EvaluateMaterialConstants(program.artifact, {}, workspace, Span<float>(floats))
                  .Error() == ErrorCode::InvalidArgument);
    }
}

// 렌더 상태와 텍스처 slot 대상이다.
TEST(MaterialRuntime_RenderStateAndTextureReference) {
    SystemAllocator allocator;
    MaterialShaderTraits traits(allocator);
    traits.blendMode = BlendMode::Masked;
    traits.twoSided = true;
    traits.shadingModels = 0x3;
    traits.usesOpacityMask = true;
    traits.usesPdo = true;
    traits.castsShadow = false;
    traits.castsRayTracedShadow = false;
    traits.engineDefaultMaterial = true;
    MaterialArtifact artifact(allocator);
    REQUIRE(WriteMaterialShaderTraits(traits, artifact.traits));
    artifact.floatVectors = 2;
    MaterialTextureSlot asset;
    asset.texture = 4;
    MaterialTextureSlot parameterSlot;
    parameterSlot.source = MaterialTextureSource::Parameter;
    parameterSlot.parameter = 0;
    parameterSlot.texture = 1;
    REQUIRE(artifact.textures.TryPushBack(asset));
    REQUIRE(artifact.textures.TryPushBack(parameterSlot));

    MaterialRenderState state;
    REQUIRE(MakeMaterialRenderState(artifact, state));
    CHECK(state.blendMode == BlendMode::Masked && state.twoSided && state.shadingModels == 0x3);
    CHECK(state.usesOpacityMask && state.usesPdo && !state.usesWpo && state.engineDefaultMaterial);
    CHECK(!state.castsShadow && !state.castsRayTracedShadow);
    CHECK(state.floatVectors == 2 && state.textureSlots == 2);

    Array<MaterialParameterInfo> parameters(allocator);
    MaterialParameterInfo info(allocator);
    info.texture = 3;
    REQUIRE(parameters.TryPushBack(Move(info)));
    CHECK(MaterialTextureReference(artifact, parameters.View(), 0) == 4);
    CHECK(MaterialTextureReference(artifact, parameters.View(), 1) == 3);
    // 파라미터 번호가 표 밖이면 계약 위반이라 NoMaterialReference다(slot 텍스처로 대체하지 않는다).
    CHECK(MaterialTextureReference(artifact, {}, 1) == NoMaterialReference);
    CHECK(MaterialTextureReference(artifact, parameters.View(), 2) == NoMaterialReference);

    artifact.traits[0] ^= 0xffu;
    CHECK(MakeMaterialRenderState(artifact, state).Error() == ErrorCode::CorruptData);
}

// artifact 고르기: (형식, 품질)이 같은 항목, 없으면 그 형식의 품질 None, 그것도 없으면 없음이다
// (Renderer 23.4절 — UI 렌더러와 공유, UiToolkit 41.4절 b3).
TEST(MaterialRuntime_SelectArtifact) {
    SystemAllocator allocator;
    Array<MaterialFormatArtifact> entries(allocator);
    const auto add = [&](StringView format, MaterialQualityLevel quality,
                         uint32 artifact) noexcept {
        MaterialFormatArtifact entry(allocator);
        REQUIRE(entry.formatId.TryAssign(format));
        entry.quality = quality;
        entry.artifact = artifact;
        REQUIRE(entries.TryPushBack(Move(entry)));
    };
    add("D3D11_SM5", MaterialQualityLevel::None, 0);
    add("D3D12_SM6", MaterialQualityLevel::High, 1);
    add("D3D12_SM6", MaterialQualityLevel::None, 2);
    add("D3D12_SM6", MaterialQualityLevel::Low, 3);

    const auto pick = [&](StringView format, MaterialQualityLevel quality) noexcept {
        const MaterialFormatArtifact* chosen =
            SelectMaterialArtifact(entries.View(), format, quality);
        return chosen != nullptr ? static_cast<int64>(chosen->artifact) : -1;
    };
    // 품질이 맞는 항목이 None보다 앞선다(표 순서와 무관 — Low는 None 뒤에 있다).
    CHECK(pick("D3D12_SM6", MaterialQualityLevel::High) == 1);
    CHECK(pick("D3D12_SM6", MaterialQualityLevel::Low) == 3);
    // 그 품질이 없으면 None이다.
    CHECK(pick("D3D12_SM6", MaterialQualityLevel::Medium) == 2);
    CHECK(pick("D3D12_SM6", MaterialQualityLevel::None) == 2);
    CHECK(pick("D3D11_SM5", MaterialQualityLevel::High) == 0);
    // 형식 artifact가 없으면 없음이다(다른 형식의 None으로 넘어가지 않는다).
    CHECK(pick("VULKAN_SM5", MaterialQualityLevel::None) == -1);
    CHECK(SelectMaterialArtifact({}, "D3D12_SM6", MaterialQualityLevel::None) == nullptr);
}

} // namespace material_runtime_tests_file
