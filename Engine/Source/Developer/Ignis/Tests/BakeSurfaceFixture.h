#pragma once

#include "../Private/Surface/BakeSurfaceEvaluate.h"
#include "../Private/Surface/BakeSurfaceGrid.h"
#include "BakeMaterialSupplyFixture.h"
#include "BakeMaterialTestConstants.h"

#include <Core/Math/Float16.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <Material/MaterialLightBakeSettings.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>
#include <TestSupport/Test.h>

// 표면 평가 시험 틀이다(Docs/Design/Ignis 14.9.7절 "표면 데이터" — World 없이): 손으로 만든 모듈 →
// 계획 → 격자·정점 평가. 메시와 인스턴스는 SupplyFixture 것이다(라이트맵 채널 1이 0.25–0.75
// 사각형).
//
// 사용 예:
//   SurfaceFixture f;
//   f.Output(IrEntry::Surface, "BaseColor", f.Color(0.5f, 0.5f, 0.5f));
//   REQUIRE(f.Build());
//   REQUIRE(f.EvaluateCanvas());
//   CHECK(f.At(f.channels.albedo, 0) == 0.5f);
namespace rocks::bake_surface_test {

inline constexpr uint32 MaxSurfaceOutputs = 8;
// 모듈의 shading model 집합 bit다.
inline constexpr uint32 LitModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
inline constexpr uint32 UnlitModels = 1u << static_cast<uint32>(ShadingModel::Unlit);

struct SurfaceFixture {
    bake_material_test::SupplyFixture supply;
    material::IrBuilder builder{supply.allocator};
    material::IrModule module{supply.allocator};
    material::MaterialTraitsDesc traits;
    MaterialLightBakeSettings settings;
    uint32 shadingModels = LitModels;
    material::IrResult outputs[MaxSurfaceOutputs];
    uint32 outputCount = 0;
    // CustomizedUv0 결과를 이미 냈는지다.
    bool writesUv0 = false;
    bake_surface::BakeSurfacePlan plan;
    bake_surface::BakeSurfaceGrid grid{supply.allocator};
    BakeSurfaceChannels channels{supply.allocator};

    material::IrValueId Take(Result<material::IrValueId> result) noexcept {
        CHECK(result.IsOk());
        return result ? result.Value() : material::NoIrValue;
    }

    material::IrValueId Float(float value) noexcept {
        const float components[] = {value};
        return Take(builder.FloatConstant(components));
    }

    material::IrValueId Color(float x, float y, float z) noexcept {
        const float components[] = {x, y, z};
        return Take(builder.FloatConstant(components));
    }

    material::IrValueId UInt(uint32 value) noexcept {
        const uint32 components[] = {value};
        return Take(builder.UIntConstant(components));
    }

    material::IrValueId Binary(material::IrOp op, material::IrValueId x,
                               material::IrValueId y) noexcept {
        return Take(builder.Binary(op, x, y));
    }

    // name 문맥 값이다(형은 문맥 값 테이블에서 온다).
    material::IrValueId Context(StringView name, material::IrFrequency frequency,
                                Span<const material::IrValueId> arguments = {}) noexcept {
        const uint32 index = bake_material_test::ContextIndex(name);
        const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
        CHECK(index < values.Size());
        if (index >= values.Size()) {
            return material::NoIrValue;
        }

        material::IrType type;
        CHECK(material::MaterialContextValueIrType(values[index], type));
        return Take(
            builder.Extern(index, material::IrExternVariant::Current, type, frequency, arguments));
    }

    // UV0이다. 번역기처럼 정점 결과 CustomizedUv0도 처음 한 번 낸다(픽셀 TexCoord는 그 값의
    // 보간이다 — 없으면 0이다).
    material::IrValueId Uv0() noexcept {
        const material::IrValueId channel[] = {UInt(0)};
        const material::IrValueId uv = Context("TexCoord", material::IrFrequency::Vertex, channel);
        if (!writesUv0) {
            writesUv0 = true;
            Output(material::IrEntry::Vertex, "CustomizedUv0", uv);
        }

        return uv;
    }

    // 격자 texel 중심(x + 0.5, y + 0.5)이다.
    material::IrValueId Texel() noexcept {
        return Context("PixelPosition", material::IrFrequency::Instance);
    }

    // (value.x, value.y, 0)이다.
    material::IrValueId Widen(material::IrValueId value) noexcept {
        return Take(builder.Append(value, Float(0.0f)));
    }

    void Output(material::IrEntry entry, StringView slot, material::IrValueId value) noexcept {
        outputs[outputCount++] = material::IrResult{entry, slot, value};
    }

    // 모듈과 상수 블록을 만든다.
    bool BuildModule() noexcept {
        if (!BuildIrModule(builder, Span<const material::IrResult>(outputs, outputCount), module)) {
            return false;
        }

        module.SetShadingModels(shadingModels);
        return bake_material_test::EvaluateTestConstants(supply.allocator, module, {},
                                                         supply.values.constants)
            .IsOk();
    }

    // 모든 채널이 인스턴스 공간이다.
    static constexpr BakeSurfaceChannelUse Instanced{true, true, true, true, true};

    Result<bake_surface::BakeSurfacePlan>
    Plan(const BakeSurfaceChannelUse& instanceChannels = {}) const noexcept {
        return bake_surface::MakeBakeSurfacePlan(module, traits, settings, instanceChannels);
    }

    // 모듈, 상수, 계획을 만든다.
    bool Build(const BakeSurfaceChannelUse& instanceChannels = {}) noexcept {
        if (!BuildModule()) {
            return false;
        }

        auto made = Plan(instanceChannels);
        if (!made) {
            return false;
        }

        plan = made.Value();
        return true;
    }

    // pass의 평가 입력이다. instanced면 SupplyFixture 메시·인스턴스를 쓴다.
    bake_surface::BakeSurfaceEvaluation Evaluation(uint32 pass, uint32 side,
                                                   const bake_surface::BakeGridGeometry& geometry,
                                                   bool instanced) noexcept {
        bake_surface::BakeSurfaceEvaluation evaluation;
        evaluation.module = &module;
        evaluation.plan = &plan;
        evaluation.pass = pass;
        evaluation.table = &supply.table;
        evaluation.values = &supply.values;
        evaluation.view.gridSide = side;
        evaluation.mesh = instanced ? &supply.mesh : nullptr;
        evaluation.instance = instanced ? &supply.instance : nullptr;
        evaluation.quads = grid.quads.View();
        evaluation.geometry = geometry;
        evaluation.channels = &channels;
        return evaluation;
    }

    // 묶음을 taskBatches개씩 나눠 뒤에서부터 평가한다(작업 순서와 결과가 무관하다). 실패가 있으면
    // 거짓이다.
    bool EvaluateAll(const bake_surface::BakeSurfaceEvaluation& evaluation,
                     uint32 taskBatches = bake_surface::BakeSurfaceTaskBatches) noexcept {
        const uint32 batches = bake_surface::BakeSurfaceBatchCount(evaluation);
        const uint32 tasks = (batches + taskBatches - 1) / taskBatches;
        for (uint32 task = tasks; task > 0; --task) {
            const uint32 first = (task - 1) * taskBatches;
            const uint32 left = batches - first;
            auto failure = bake_surface::EvaluateBakeSurfaceBatches(
                supply.allocator, evaluation, first, left < taskBatches ? left : taskBatches);
            if (!failure || failure.Value().HasValue()) {
                return false;
            }
        }

        return true;
    }

    // 재질 공간의 모든 pass를 평가한다.
    bool EvaluateCanvas(uint32 taskBatches = bake_surface::BakeSurfaceTaskBatches) noexcept {
        const bake_surface::BakeGridGeometry canvas = bake_surface::BakeCanvasGeometry();
        for (uint32 pass = 0; pass < plan.passCount; ++pass) {
            const uint32 side = plan.passes[pass].size;
            if (!bake_surface::CoverBakeSurfaceGrid(canvas, side, false, grid) ||
                !bake_surface::PrepareBakeSurfaceChannels(
                    plan.passes[pass].channels, side, static_cast<usize>(side) * side, channels) ||
                !EvaluateAll(Evaluation(pass, side, canvas, false), taskBatches)) {
                return false;
            }
        }

        return true;
    }

    // SupplyFixture 메시의 라이트맵 격자다.
    bake_surface::BakeGridGeometry MeshGeometry() const noexcept {
        bake_surface::BakeGridGeometry geometry;
        geometry.indices = supply.indices;
        geometry.uvs = Span<const Vec2>(supply.texCoords + bake_material_test::SupplyVertices,
                                        bake_material_test::SupplyVertices);
        geometry.triangleCount = bake_material_test::SupplyIndices / 3;
        return geometry;
    }

    // 인스턴스 공간의 pass 하나를 한 변 side인 라이트맵 격자로 평가한다.
    bool EvaluateMesh(uint32 side) noexcept {
        const bake_surface::BakeGridGeometry geometry = MeshGeometry();
        return bake_surface::CoverBakeSurfaceGrid(geometry, side, true, grid).IsOk() &&
               bake_surface::PrepareBakeSurfaceChannels(plan.passes[0].channels, side,
                                                        static_cast<usize>(side) * side, channels)
                   .IsOk() &&
               EvaluateAll(Evaluation(0, side, geometry, true));
    }

    // 채널 값이다.
    static float At(const BakeSurfaceImage& image, usize element, uint32 component = 0) noexcept {
        return Float16::FromBits(image.values[element * image.components + component]).ToFloat();
    }

    // 모든 원소가 value인지다.
    static bool AllAre(const BakeSurfaceImage& image, const Vec3& value) noexcept {
        const float expected[] = {value.x, value.y, value.z};
        const usize elements = image.values.Size() / image.components;
        for (usize element = 0; element < elements; ++element) {
            for (uint32 component = 0; component < image.components; ++component) {
                if (At(image, element, component) != expected[component]) {
                    return false;
                }
            }
        }

        return elements > 0;
    }
};

} // namespace rocks::bake_surface_test
