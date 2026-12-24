#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <Core/Math/MathUtility.h>
#include <Shared/LayeredSurfaceLayout.h>

// 다층 표면 화소 데이터 왕복 probe의 CPU 쪽이다(Docs/Design/LayeredSurface 8.2·8.3절 LS2a).
// 사례의 기능 조합을 셰이더와 같은 입력으로 다시 만들어 화소 종류·단어 수·머리·상태를 따로
// 계산한다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;
using namespace rocks::render;

constexpr uint32 LayeredCases = 11u * 1024u;
constexpr uint32 LayeredGroupThreads = 64;
constexpr uint32 RecordsPerCase = 5;
constexpr uint32 WordsPerRecord = 4;
constexpr uint32 WordsPerCase = RecordsPerCase * WordsPerRecord;
constexpr uint32 KindCount = 8;
constexpr uint32 DedicatedCount = 6;

// 셰이더 ProbeSlab의 상태 비트와 고르기에 쓰는 난수 비트다.
struct SlabInput {
    uint32 state = 0;
    bool simpleClearCoat = false;
    bool sameFuzzRoughness = false;
};

SlabInput MakeSlabInput(uint32 c, uint32 stream) noexcept {
    constexpr uint32 FeatureBits =
        LayeredStateHaze | LayeredStateF90 | LayeredStateFuzz | LayeredStateThin;
    constexpr uint32 ClearCoatBit = 0x10000000u;
    constexpr uint32 SameRoughnessBit = 0x20000000u;
    constexpr uint32 ScatterKinds = 7;
    const uint32 bits = ProbeBits(c, stream, 0);
    const bool plain = (c & 3u) == 0;
    SlabInput input;
    input.state = plain ? 0u : bits & FeatureBits;
    input.state |= (c & 7u) == 7u ? bits & LayeredStateAnisotropy : 0u;
    uint32 scatter = plain ? 0u : (bits >> 20) % ScatterKinds;
    scatter = scatter == LayeredScatterTransmittanceShadow ? LayeredScatterNone : scatter;
    input.state |= scatter << LayeredStateScatterShift;
    input.state |= scatter != LayeredScatterNone ? LayeredStateMeanFreePath : 0u;
    input.simpleClearCoat = (input.state & LayeredStateHaze) != 0 && (bits & ClearCoatBit) != 0;
    input.sameFuzzRoughness = (bits & SameRoughnessBit) != 0;
    return input;
}

uint32 ScatterOf(uint32 state) noexcept {
    return (state >> LayeredStateScatterShift) & ((1u << LayeredStateScatterBits) - 1u);
}

uint32 FeatureWords(uint32 state) noexcept {
    uint32 words = (state & (LayeredStateF90 | LayeredStateHaze)) != 0 ? 1u : 0u;
    words += ScatterOf(state) != LayeredScatterNone ? 1u : 0u;
    words += (state & LayeredStateFuzz) != 0 ? 1u : 0u;
    words += (state & LayeredStateTransmittanceAbove) != 0 ? 1u : 0u;
    return words;
}

struct Expected {
    uint32 kind = LayeredKindNone;
    uint32 mode = LayeredDedicatedNone;
    uint32 words = 0;
    // 푼 상태(회색 무게 값 10 bit는 뺀다)다. slab이 아니면 보지 않는다.
    uint32 state = 0;
};

uint32 ExpectedMode(const SlabInput& input) noexcept {
    const uint32 scatter = ScatterOf(input.state);
    const bool fuzz = (input.state & LayeredStateFuzz) != 0;
    const bool thin = (input.state & LayeredStateThin) != 0;
    if (input.simpleClearCoat) {
        return LayeredDedicatedClearCoat;
    }

    if (fuzz) {
        return input.sameFuzzRoughness && scatter == LayeredScatterNone ? LayeredDedicatedCloth
                                                                        : LayeredDedicatedNone;
    }

    if (thin) {
        return LayeredDedicatedNone;
    }

    switch (scatter) {
    case LayeredScatterWrap:
        return LayeredDedicatedWrap;
    case LayeredScatterTwoSidedWrap:
        return LayeredDedicatedTwoSidedWrap;
    case LayeredScatterProfile:
        return LayeredDedicatedProfile;
    default:
        return LayeredDedicatedNone;
    }
}

uint32 DedicatedState(uint32 mode) noexcept {
    constexpr uint32 Base = LayeredStateGreyWeight | LayeredStateTopLayer;
    const auto scattering = [](uint32 kind) noexcept {
        return (kind << LayeredStateScatterShift) | LayeredStateMeanFreePath;
    };

    switch (mode) {
    case LayeredDedicatedClearCoat:
        return Base | LayeredStateHaze;
    case LayeredDedicatedCloth:
        return Base | LayeredStateFuzz;
    case LayeredDedicatedWrap:
        return Base | scattering(LayeredScatterWrap);
    case LayeredDedicatedTwoSidedWrap:
        return Base | scattering(LayeredScatterTwoSidedWrap);
    default:
        return Base | scattering(LayeredScatterProfile) | LayeredStateHaze;
    }
}

Expected ExpectedCase(uint32 c, uint32 basisCount) noexcept {
    constexpr uint32 EyeForm = 8;
    constexpr uint32 HairForm = 9;
    constexpr uint32 WaterForm = 10;
    constexpr uint32 ToonForm = 11;
    // 나머지 12도 Toon이다(LayeredSurfaceProbes.rsf).
    constexpr uint32 FormCount = 13;
    constexpr uint32 FirstTwoClosureForm = 6;
    constexpr uint32 LastSlabStream = 40;
    constexpr uint32 SlabWords = 3;
    constexpr uint32 SingleBits = LayeredStateHaze | LayeredStateF90 | LayeredStateMeanFreePath |
                                  LayeredStateFuzz | LayeredStateThin;
    const uint32 form = math::Min(c % FormCount, ToonForm);
    Expected expected;
    if (form >= EyeForm) {
        expected.kind = form == EyeForm    ? LayeredKindEye
                        : form == HairForm ? LayeredKindHair
                        : form == ToonForm ? LayeredKindToon
                                           : LayeredKindWater;
        expected.words = form == WaterForm ? 2u : 3u;
        return expected;
    }

    const SlabInput first = MakeSlabInput(c, 0);
    const bool two = form >= FirstTwoClosureForm;
    if (two || (first.state & LayeredStateAnisotropy) != 0) {
        const bool colored = (c & 32u) != 0;
        const bool covered = (c & 64u) != 0;
        expected.kind = LayeredKindComplex;
        expected.state = two ? MakeSlabInput(c, LastSlabStream).state : first.state;
        expected.state |= colored ? 0u : LayeredStateGreyWeight;
        expected.state |= covered ? LayeredStateTransmittanceAbove : 0u;
        // DefaultLayeredSlab의 최상층 표지는 ProbeSlab이 지운다.
        expected.words = 1u + basisCount + SlabWords + (colored ? 1u : 0u) +
                         FeatureWords(expected.state) +
                         (two ? SlabWords + FeatureWords(first.state) : 0u);
        return expected;
    }

    if ((first.state & SingleBits) == 0) {
        expected.kind = LayeredKindSimple;
        expected.words = 2;
        expected.state = LayeredStateGreyWeight | LayeredStateTopLayer;
        return expected;
    }

    expected.kind = LayeredKindSingle;
    expected.mode = ExpectedMode(first);
    if (expected.mode == LayeredDedicatedNone) {
        expected.words = SlabWords + FeatureWords(first.state);
        expected.state = first.state | LayeredStateGreyWeight | LayeredStateTopLayer;
    } else {
        expected.words = SlabWords;
        expected.state = DedicatedState(expected.mode);
    }

    return expected;
}

// 머리 단어에서 CPU가 아는 칸이다. 나머지(거칠기·색)는 왕복 오차로 본다.
bool HeaderMatches(const Expected& expected, uint32 word, uint32 closureFields, uint32 flags,
                   float occlusion) noexcept {
    const uint32 occlusionCode = static_cast<uint32>(occlusion * 255.0f + 0.5f);
    const uint32 common = expected.kind | flags | (occlusionCode << LayeredOcclusionShift);
    bool matches = (word & LayeredHeaderCommonMask) == common;
    if (expected.kind == LayeredKindComplex) {
        const uint32 closures = closureFields & 0xffu;
        const uint32 bases = (closureFields >> 8) & 0xffu;
        const uint32 types = closureFields >> 16;
        matches = matches &&
                  word >> LayeredHeaderCommonBits ==
                      (closures | (bases << (LayeredBasisCountShift - LayeredHeaderCommonBits)) |
                       (types << (LayeredBasisTypesShift - LayeredHeaderCommonBits)));
    } else if (expected.kind == LayeredKindSingle) {
        const uint32 mode = (word >> LayeredDedicatedShift) & ((1u << LayeredDedicatedBits) - 1u);
        const uint32 state =
            (word >> LayeredSingleStateShift) & ((1u << LayeredSingleStateBits) - 1u);
        matches = matches && mode == expected.mode &&
                  (mode != LayeredDedicatedNone || state == expected.state);
    }

    return matches;
}

// 묶음별 허용 오차다. n bit 반올림은 0.5 / (2^n − 1), 잡음을 더한 내림은 1 / (2^n − 1), 가수 5 bit
// float는 상대 1/64다. 끝자리 여유를 조금 더한다.
struct ErrorBound {
    const char* name;
    uint32 word;
    float limit;
};

constexpr ErrorBound ErrorBounds[] = {
    // 파랑 6 bit 내림
    {"colors", 8, 1.0f / 63.0f + 2.0e-4f},
    {"weight", 9, 1.0f / 64.0f + 2.0e-4f},
    {"8 bit values", 10, 0.5f / 255.0f + 1.0e-4f},
    // F90의 색차는 0이 부호 격자에 있도록 128을 빼고 풀어 오차가 1/255까지다. 성분의 차
    // B − G = −(Co + 2Cg)에는 그 오차가 세 번 더해진다.
    {"haze and F90", 11, 3.0f / 255.0f + 5.0e-4f},
    {"scatter", 12, 1.0f / 64.0f + 2.0e-4f},
    {"fuzz", 13, 1.0f / 63.0f + 2.0e-4f},
    {"transmittance above", 14, 0.5f / 255.0f + 1.0e-4f},
    // 접선 각 8 bit(가운데에서 두 배)와 법선 11 bit 격자
    {"shared bases", 15, 1.0f / 255.0f + 2.0e-3f},
    {"top layer", 16, 0.5f / 255.0f + 1.0e-4f},
    // 파랑 MFP는 가수 4 bit 내림이다(셰이더가 1/4로 줄여 낸다).
    {"scatter data", 17, (1.0f / 32.0f + 1.0f / 64.0f) * 0.25f + 5.0e-4f},
    {"eye, hair, water and toon", 18, 1.0f / 63.0f + 2.0e-4f},
};

void CheckLayeredRecords(ProbeContext& context, const Array<uint32>& words) noexcept {
    uint32 kindErrors = 0;
    uint32 countErrors = 0;
    uint32 headerErrors = 0;
    uint32 stateErrors = 0;
    uint32 readErrors = 0;
    uint32 kinds[KindCount] = {};
    uint32 modes[DedicatedCount] = {};
    float worst[sizeof(ErrorBounds) / sizeof(ErrorBounds[0])] = {};
    constexpr uint32 StateMask = (1u << LayeredStateWeightShift) - 1u;
    for (uint32 c = 0; c < LayeredCases; ++c) {
        const uint32* record = words.Data() + static_cast<usize>(c) * WordsPerCase;
        const uint32 kind = record[0] & 0xffu;
        const uint32 mode = record[0] >> 8;
        const Expected expected = ExpectedCase(c, (record[1] >> 8) & 0xffu);
        const bool sameKind = kind == expected.kind && mode == expected.mode;
        const bool sameCount = record[2] == expected.words;
        const bool sameHeader =
            HeaderMatches(expected, record[3], record[1], record[6], BitsToFloat(record[7]));
        const bool slab = expected.kind == LayeredKindSimple ||
                          expected.kind == LayeredKindSingle || expected.kind == LayeredKindComplex;
        const bool sameState = !slab || (record[5] & StateMask) == expected.state;
        const bool sameRead = record[19] == record[2];
        if (!(sameKind && sameCount && sameHeader && sameState && sameRead) &&
            kindErrors + countErrors + headerErrors + stateErrors + readErrors == 0) {
            printf("    first mismatch: case %u kind %u.%u (expected %u.%u), words %u (%u), read "
                   "%u, header 0x%08x, state 0x%08x (0x%08x)\n",
                   c, kind, mode, expected.kind, expected.mode, record[2], expected.words,
                   record[19], record[3], record[5], expected.state);
        }

        kindErrors += sameKind ? 0u : 1u;
        countErrors += sameCount ? 0u : 1u;
        headerErrors += sameHeader ? 0u : 1u;
        stateErrors += sameState ? 0u : 1u;
        readErrors += sameRead ? 0u : 1u;
        kinds[kind < KindCount ? kind : 0u] += 1;
        modes[mode < DedicatedCount ? mode : 0u] += 1;
        usize bound = 0;
        for (const ErrorBound& entry : ErrorBounds) {
            const float error = BitsToFloat(record[entry.word]);
            // NaN도 넘은 것으로 센다.
            worst[bound] = !(error <= worst[bound]) ? error : worst[bound];
            ++bound;
        }
    }

    bool covered = true;
    for (uint32 kind = LayeredKindSimple; kind < KindCount; ++kind) {
        covered = covered && kinds[kind] != 0;
    }

    for (const uint32 count : modes) {
        covered = covered && count != 0;
    }

    char detail[256];
    snprintf(detail, sizeof(detail),
             "%u cases: %u wrong kinds, %u word counts, %u headers, %u states, %u read counts, "
             "every kind and dedicated layout %s",
             LayeredCases, kindErrors, countErrors, headerErrors, stateErrors, readErrors,
             covered ? "covered" : "NOT covered");
    ReportProbe(context, "LayeredSurface.Layout",
                kindErrors + countErrors + headerErrors + stateErrors + readErrors == 0 && covered,
                detail);
    usize bound = 0;
    for (const ErrorBound& entry : ErrorBounds) {
        char label[96];
        snprintf(label, sizeof(label), "LayeredSurface.RoundTrip %s", entry.name);
        snprintf(detail, sizeof(detail), "worst error %.6f (limit %.6f)",
                 static_cast<double>(worst[bound]), static_cast<double>(entry.limit));
        ReportProbe(context, label, worst[bound] <= entry.limit, detail);
        ++bound;
    }
}

} // namespace

void RunLayeredSurfaceProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::LayeredSurfaceProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "LayeredSurface.Layout", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = WordsPerRecord * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok = CreateStorage(device, context.allocator, LayeredCases * RecordsPerCase * RecordBytes,
                            RecordBytes, false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.control.y = LayeredCases;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(LayeredCases / LayeredGroupThreads);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(LayeredCases) * WordsPerCase);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "LayeredSurface.Layout", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckLayeredRecords(context, words);
}

} // namespace sandbox::engine_shaders
