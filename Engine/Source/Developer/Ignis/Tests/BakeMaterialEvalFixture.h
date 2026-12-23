#pragma once

#include "../Private/Material/BakeContextTable.h"
#include "../Private/Material/BakeMaterialEvaluator.h"
#include "BakeMaterialTestConstants.h"
#include "BakeMaterialTestInputs.h"

#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <TestSupport/Test.h>

// 해석기 시험 틀이다(빌더 → 모듈 → 평가기 준비). 출력 i는 Surface 결과 "Ri"이고 모듈에서 다시
// 매긴 번호로 찾는다. 단계 시험은 Vertex·Normal 결과를 더하고(extras), 격자 묶음에 무게중심을 준다.
namespace rocks::bake_material_test {

inline constexpr uint32 MaxTestOutputs = 24;
inline constexpr uint32 MaxTestExtras = 16;
inline constexpr StringView OutputSlots[MaxTestOutputs] = {
    "R0",  "R1",  "R2",  "R3",  "R4",  "R5",  "R6",  "R7",  "R8",  "R9",  "R10", "R11",
    "R12", "R13", "R14", "R15", "R16", "R17", "R18", "R19", "R20", "R21", "R22", "R23"};

struct EvalFixture {
    SystemAllocator allocator;
    material::IrBuilder builder{allocator};
    material::IrModule module{allocator};
    TestInputs inputs;
    // 표면 용도의 규칙이다(다른 용도는 시험이 다시 Build한다).
    bake_material::BakeContextTable table{allocator};
    bake_material::BakeMaterialEvaluator evaluator{allocator};
    bake_material::BakeMaterialEvaluatorOptions options;
    // 상수 블록 평가의 입력(Build 전에 정한다)과 그 결과다(inputs.constants가 가리킨다).
    TestConstantOptions constantOptions;
    Array<float> constants{allocator};
    material::IrValueId outputs[MaxTestOutputs] = {};
    uint32 outputCount = 0;
    // 결과로 더할 Vertex·Normal 진입점 값이다(Build 전에 Extra로 넣는다).
    material::IrResult extras[MaxTestExtras];
    uint32 extraCount = 0;
    // 격자 묶음의 무게중심(칸마다 b1, b2)과 담는 칸이다.
    float barycentrics[bake_material::BakeMaterialLanes * 2] = {};
    uint64 resultLanes = bake_material::AllBakeMaterialLanes;

    EvalFixture() noexcept {
        CHECK(table.Build(bake_material::BakeMaterialUse::Surface).IsOk());
    }

    material::IrValueId Take(Result<material::IrValueId> result) noexcept {
        CHECK(result.IsOk());
        return result ? result.Value() : material::NoIrValue;
    }

    material::IrValueId Input(StringView name, material::IrType type,
                              material::IrFrequency frequency) noexcept {
        return Take(builder.Extern(ContextIndex(name), material::IrExternVariant::Current, type,
                                   frequency, Span<const material::IrValueId>()));
    }

    // TexCoord(channel) 문맥 값이다(lowering처럼 빈도 Vertex).
    material::IrValueId TexCoord(material::IrValueId channel) noexcept {
        const material::IrValueId arguments[] = {channel};
        return Take(builder.Extern(ContextIndex("TexCoord"), material::IrExternVariant::Current,
                                   material::IrFloat(2), material::IrFrequency::Vertex, arguments));
    }

    material::IrValueId UInt(uint32 value) noexcept {
        const uint32 components[] = {value};
        return Take(builder.UIntConstant(components));
    }

    material::IrValueId Float(float value) noexcept {
        const float components[] = {value};
        return Take(builder.FloatConstant(components));
    }

    material::IrValueId Unary(material::IrOp op, material::IrValueId x) noexcept {
        return Take(builder.Unary(op, x));
    }

    material::IrValueId Binary(material::IrOp op, material::IrValueId x,
                               material::IrValueId y) noexcept {
        return Take(builder.Binary(op, x, y));
    }

    material::IrValueId Swizzle(material::IrValueId x, Span<const uint8> components) noexcept {
        return Take(builder.Swizzle(x, components));
    }

    void Extra(material::IrEntry entry, StringView slot, material::IrValueId value) noexcept {
        REQUIRE(extraCount < MaxTestExtras);
        extras[extraCount++] = material::IrResult{entry, slot, value};
    }

    // values와 extras를 결과로 모듈을 만들고 상수 블록을 평가한다(준비 전).
    bool BuildModule(Span<const material::IrValueId> values) noexcept {
        material::IrResult results[MaxTestOutputs + MaxTestExtras];
        outputCount = static_cast<uint32>(values.Size());
        for (uint32 index = 0; index < outputCount; ++index) {
            results[index] =
                material::IrResult{material::IrEntry::Surface, OutputSlots[index], values[index]};
        }

        for (uint32 index = 0; index < extraCount; ++index) {
            results[outputCount + index] = extras[index];
        }

        if (!BuildIrModule(builder,
                           Span<const material::IrResult>(results, outputCount + extraCount),
                           module)) {
            return false;
        }

        for (uint32 index = 0; index < outputCount; ++index) {
            outputs[index] = material::NoIrValue;
            for (const material::IrResult& result : module.Results()) {
                if (result.entry == material::IrEntry::Surface &&
                    result.slot == OutputSlots[index]) {
                    outputs[index] = result.value;
                }
            }
        }

        if (!EvaluateTestConstants(allocator, module, constantOptions, constants)) {
            return false;
        }

        inputs.constants = constants.View();
        return true;
    }

    Result<void> Prepare() noexcept {
        return evaluator.Prepare(module, Span<const material::IrValueId>(outputs, outputCount),
                                 table, options);
    }

    // values를 결과로 모듈을 만들고 평가기를 준비한다.
    bool Build(Span<const material::IrValueId> values) noexcept {
        return BuildModule(values) && Prepare().IsOk();
    }

    // 묶음 하나를 평가한다. 격자 묶음은 barycentrics·resultLanes를 쓴다(withBarycentrics가
    // 거짓이면 null).
    Result<void>
    Run(uint32 lanes,
        bake_material::BakeMaterialBatchKind kind = bake_material::BakeMaterialBatchKind::Grid,
        bool withBarycentrics = true) noexcept {
        bake_material::BakeMaterialBatch batch;
        batch.kind = kind;
        batch.laneCount = lanes;
        batch.resultLanes = resultLanes;
        const bool grid = kind == bake_material::BakeMaterialBatchKind::Grid;
        batch.barycentrics = grid && withBarycentrics ? barycentrics : nullptr;
        return evaluator.Evaluate(batch, inputs);
    }

    // 모듈에서 다시 매긴 Surface 결과 R index의 값 번호다.
    bake_material::BakeMaterialSlot Out(uint32 index) const noexcept {
        return evaluator.Slot(outputs[index]);
    }

    uint32 Word(uint32 index, uint32 lane, uint32 word = 0) const noexcept {
        return Out(index).Lane(lane)[word];
    }

    float Value(uint32 index, uint32 lane, uint32 component = 0) const noexcept {
        return FloatOf(Word(index, lane, component));
    }
};

// 칸마다 float 하나인 입력 칸이다.
inline void FillFloats(uint32* words, Span<const float> values) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        words[index] = Bits(values[index]);
    }
}

} // namespace rocks::bake_material_test
