#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <ShaderCompilerCommon/ShaderFormatBackend.h>
#include <ShaderCompilerCommon/ShaderStatistics.h>
#include <TestSupport/Test.h>

// 값 4 Statistics(Docs/Design/ShaderSystem 16.3절 SSD103) 시험이다: 배치의 왕복과 손상 거부, SPIR-V
// 명령 세기, 워커 결과에 더하기. 실제 도구의 수는 ShaderReloadTests가 본다.
using namespace rocks;

namespace shader_statistics_tests_file {

using namespace rocks::shader;

namespace {

SystemAllocator& StatisticsAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

constexpr uint32 Magic = 0x07230203;

// 명령 하나의 첫 word다.
constexpr uint32 Op(uint32 opcode, uint32 words = 1) noexcept {
    return (words << 16) | opcode;
}

} // namespace

TEST(ShaderStatistics_RoundTripsAndRejectsCorruption) {
    const ShaderStatistics value{.source = ShaderStatisticsSource::Dxil,
                                 .instructions = 307,
                                 .textureInstructions = 4,
                                 .flowControlInstructions = 2};
    Array<uint8> bytes(StatisticsAllocator());
    REQUIRE(EncodeShaderStatistics(value, bytes));
    auto decoded = DecodeShaderStatistics(bytes.View());
    REQUIRE(decoded);
    CHECK(decoded.Value() == value);

    // 잘림, 남는 byte, 다른 버전, 모르는 종류.
    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(DecodeShaderStatistics(bytes.View().Left(size)).Error() == ErrorCode::CorruptData);
    }

    constexpr usize SourceAt = sizeof(uint32);
    ++bytes[0];
    CHECK(DecodeShaderStatistics(bytes.View()).Error() == ErrorCode::CorruptData);
    --bytes[0];
    for (const uint8 source : {uint8{0}, uint8{4}}) {
        bytes[SourceAt] = source;
        CHECK(DecodeShaderStatistics(bytes.View()).Error() == ErrorCode::CorruptData);
    }

    bytes[SourceAt] = static_cast<uint8>(ShaderStatisticsSource::Dxil);
    CHECK(DecodeShaderStatistics(bytes.View()));
    REQUIRE(bytes.TryPushBack(uint8{0}));
    CHECK(DecodeShaderStatistics(bytes.View()).Error() == ErrorCode::CorruptData);
    CHECK(
        EncodeShaderStatistics({.source = static_cast<ShaderStatisticsSource>(9)}, bytes).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());
}

TEST(ShaderStatistics_CountsSpirvInstructions) {
    // 함수 밖의 명령(OpCapability 17, OpConstant 43)은 세지 않는다.
    const uint32 module[] = {
        Magic,      0x00010300, 0,          20,        0,  Op(17, 2), 1, Op(43, 4),
        2,          3,          0,          Op(54, 5), 2,  5,         0, 6, // OpFunction
        Op(248, 2), 7,                                                      // OpLabel
        Op(8, 4),   1,          1,          1,                              // OpLine
        Op(61, 4),  2,          8,          3,                              // OpLoad: 1
        Op(65, 5),  2,          9,          3,         3,                   // OpAccessChain
        Op(80, 4),  2,          10,         8,                              // OpCompositeConstruct
        Op(81, 5),  2,          11,         10,        0,                   // OpCompositeExtract
        Op(82, 6),  2,          12,         11,        10, 0,               // OpCompositeInsert
        Op(87, 5),  2,          13,         8,         10,    // OpImageSampleImplicitLod: 2
        Op(97, 6),  2,          14,         8,         10, 3, // OpImageDrefGather: 3
        Op(98, 5),  2,          15,         8,         10, // OpImageRead: 4(텍스처 명령이 아니다)
        Op(305, 5), 2,          16,         8,         10, // OpImageSparseSampleImplicitLod: 5
        Op(247, 3), 17,         0,                         // OpSelectionMerge
        Op(250, 4), 15,         17,         18,            // OpBranchConditional: 6
        Op(317),                                           // OpNoLine
        Op(248, 2), 17,         Op(251, 3), 15,        18, // OpSwitch: 7
        Op(248, 2), 18,
        Op(253), // OpReturn: 8
        Op(56),  // OpFunctionEnd
    };
    const auto counted = CountSpirvInstructions(module);
    REQUIRE(counted);
    CHECK((counted.Value() == ShaderStatistics{.source = ShaderStatisticsSource::SpirV,
                                               .instructions = 8,
                                               .textureInstructions = 3,
                                               .flowControlInstructions = 2}));

    // 함수가 없는 모듈은 0이다.
    const uint32 empty[] = {Magic, 0x00010300, 0, 1, 0};
    const auto none = CountSpirvInstructions(empty);
    REQUIRE(none);
    CHECK(none.Value().instructions == 0);
}

TEST(ShaderStatistics_RejectsBrokenSpirv) {
    const auto rejects = [](Span<const uint32> module) noexcept {
        const auto counted = CountSpirvInstructions(module);
        return !counted && counted.Error() == ErrorCode::CorruptData;
    };
    const uint32 shortHeader[] = {Magic, 0, 0, 1};
    const uint32 wrongMagic[] = {1, 0, 0, 1, 0};
    const uint32 zeroWords[] = {Magic, 0, 0, 1, 0, 61};
    const uint32 pastTheEnd[] = {Magic, 0, 0, 1, 0, Op(61, 4), 1, 2};
    const uint32 openFunction[] = {Magic, 0, 0, 1, 0, Op(54, 2), 1};
    const uint32 nestedFunction[] = {Magic, 0, 0, 1, 0, Op(54), Op(54), Op(56)};
    const uint32 endOnly[] = {Magic, 0, 0, 1, 0, Op(56)};
    CHECK(rejects({}) && rejects(shortHeader) && rejects(wrongMagic));
    CHECK(rejects(zeroWords) && rejects(pastTheEnd));
    CHECK(rejects(openFunction) && rejects(nestedFunction) && rejects(endOnly));
}

TEST(ShaderStatistics_AddedToSuccessfulJobsOnly) {
    constexpr uint32 StatisticsValue = 4;
    const uint32 module[] = {Magic, 0, 0, 1, 0, Op(54), Op(253), Op(56)};
    ShaderWorkerJobResult result(StatisticsAllocator());
    result.status = ShaderWorkerJobStatus::Success;
    AddShaderJobStatistics(result, module);
    REQUIRE(result.status == ShaderWorkerJobStatus::Success && result.values.Size() == 1);
    CHECK(result.values[0].id == StatisticsValue);
    const auto decoded = DecodeShaderStatistics(result.values[0].bytes.View());
    REQUIRE(decoded);
    CHECK(decoded.Value().instructions == 1);

    ShaderWorkerJobResult failed(StatisticsAllocator());
    failed.status = ShaderWorkerJobStatus::CompileError;
    AddShaderJobStatistics(failed, module);
    CHECK(failed.status == ShaderWorkerJobStatus::CompileError && failed.values.IsEmpty());

    // 셀 수 없는 코드는 조용히 넘기지 않는다.
    ShaderWorkerJobResult broken(StatisticsAllocator());
    broken.status = ShaderWorkerJobStatus::Success;
    AddShaderJobStatistics(broken, Span<const uint32>(module, 3));
    CHECK(broken.status == ShaderWorkerJobStatus::ToolError);
}

} // namespace shader_statistics_tests_file
