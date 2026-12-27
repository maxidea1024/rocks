#include <ShaderCompilerCommon/ShaderStatistics.h>

#include <Platform/Memory.h>

// 값 4 Statistics 배치와 SPIR-V 명령 세기(Docs/Design/ShaderSystem 16.3절 SSD103)다. 규칙은 공개
// 헤더 주석을 따른다.
namespace rocks::shader {

namespace shader_statistics_detail {

// 뒤따르는 수의 개수(명령, 텍스처, 흐름 제어)다.
constexpr usize StatisticsCounts = 3;
constexpr usize StatisticsBytes =
    sizeof(uint32) + sizeof(uint8) + StatisticsCounts * sizeof(uint32);

constexpr uint32 StatisticsSpirvMagic = 0x07230203;
constexpr usize StatisticsSpirvHeaderWords = 5;
constexpr uint32 StatisticsOpcodeMask = 0xffff;
constexpr uint32 StatisticsWordCountShift = 16;

// SPIR-V 명령 번호다(SPIR-V 규격 3.42절).
constexpr uint32 StatisticsOpLine = 8;
constexpr uint32 StatisticsOpFunction = 54;
constexpr uint32 StatisticsOpFunctionEnd = 56;
constexpr uint32 StatisticsOpAccessChain = 65;
constexpr uint32 StatisticsOpCompositeConstruct = 80;
constexpr uint32 StatisticsOpCompositeExtract = 81;
constexpr uint32 StatisticsOpCompositeInsert = 82;
// OpImageSampleImplicitLod부터 OpImageDrefGather까지 이어진다.
constexpr uint32 StatisticsOpImageSampleFirst = 87;
constexpr uint32 StatisticsOpImageGatherLast = 97;
constexpr uint32 StatisticsOpSelectionMerge = 247;
constexpr uint32 StatisticsOpLabel = 248;
constexpr uint32 StatisticsOpBranchConditional = 250;
constexpr uint32 StatisticsOpSwitch = 251;
// OpImageSparseSampleImplicitLod부터 OpImageSparseDrefGather까지 이어진다.
constexpr uint32 StatisticsOpImageSparseFirst = 305;
constexpr uint32 StatisticsOpImageSparseLast = 315;
constexpr uint32 StatisticsOpNoLine = 317;

bool IsKnownSource(uint8 source) noexcept {
    return source >= static_cast<uint8>(ShaderStatisticsSource::Dxbc) &&
           source <= static_cast<uint8>(ShaderStatisticsSource::SpirV);
}

// 일을 거의 하지 않는 명령이다(UE CalculateSpirvInstructionCount의 목록과 줄 정보).
bool IsUncounted(uint32 opcode) noexcept {
    switch (opcode) {
    case StatisticsOpLine:
    case StatisticsOpNoLine:
    case StatisticsOpLabel:
    case StatisticsOpAccessChain:
    case StatisticsOpSelectionMerge:
    case StatisticsOpCompositeConstruct:
    case StatisticsOpCompositeExtract:
    case StatisticsOpCompositeInsert:
        return true;
    default:
        return false;
    }
}

bool IsTextureInstruction(uint32 opcode) noexcept {
    return (opcode >= StatisticsOpImageSampleFirst && opcode <= StatisticsOpImageGatherLast) ||
           (opcode >= StatisticsOpImageSparseFirst && opcode <= StatisticsOpImageSparseLast);
}

} // namespace shader_statistics_detail

Result<void> EncodeShaderStatistics(const ShaderStatistics& value, Array<uint8>& out) noexcept {
    using namespace shader_statistics_detail;
    out.Clear();
    const uint8 source = static_cast<uint8>(value.source);
    if (!IsKnownSource(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!out.TryResize(StatisticsBytes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 counts[StatisticsCounts] = {value.instructions, value.textureInstructions,
                                             value.flowControlInstructions};
    uint8* data = out.Data();
    platform::MemoryCopy(data, &ShaderStatisticsVersion, sizeof(uint32));
    data[sizeof(uint32)] = source;
    platform::MemoryCopy(data + sizeof(uint32) + sizeof(uint8), counts, sizeof(counts));
    return Result<void>::Success();
}

Result<ShaderStatistics> DecodeShaderStatistics(Span<const uint8> bytes) noexcept {
    using namespace shader_statistics_detail;
    using Out = Result<ShaderStatistics>;
    if (bytes.Size() != StatisticsBytes) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    uint32 version = 0;
    platform::MemoryCopy(&version, bytes.Data(), sizeof(version));
    const uint8 source = bytes[sizeof(uint32)];
    if (version != ShaderStatisticsVersion || !IsKnownSource(source)) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    uint32 counts[StatisticsCounts] = {};
    platform::MemoryCopy(counts, bytes.Data() + sizeof(uint32) + sizeof(uint8), sizeof(counts));
    return Out::Success({.source = static_cast<ShaderStatisticsSource>(source),
                         .instructions = counts[0],
                         .textureInstructions = counts[1],
                         .flowControlInstructions = counts[2]});
}

Result<ShaderStatistics> CountSpirvInstructions(Span<const uint32> module) noexcept {
    using namespace shader_statistics_detail;
    using Out = Result<ShaderStatistics>;
    if (module.Size() < StatisticsSpirvHeaderWords || module[0] != StatisticsSpirvMagic) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    ShaderStatistics counted{.source = ShaderStatisticsSource::SpirV};
    bool isInFunction = false;
    for (usize at = StatisticsSpirvHeaderWords; at < module.Size();) {
        const uint32 opcode = module[at] & StatisticsOpcodeMask;
        const usize words = module[at] >> StatisticsWordCountShift;
        if (words == 0 || words > module.Size() - at) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        at += words;
        if (opcode == StatisticsOpFunction || opcode == StatisticsOpFunctionEnd) {
            const bool isBegin = opcode == StatisticsOpFunction;
            if (isBegin == isInFunction) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            isInFunction = isBegin;
            continue;
        }

        if (!isInFunction || IsUncounted(opcode)) {
            continue;
        }

        ++counted.instructions;
        counted.textureInstructions += IsTextureInstruction(opcode) ? 1u : 0u;
        counted.flowControlInstructions +=
            opcode == StatisticsOpBranchConditional || opcode == StatisticsOpSwitch ? 1u : 0u;
    }

    if (isInFunction) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(counted);
}

} // namespace rocks::shader
