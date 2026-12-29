#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialTextureSampleAnalysis.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>
#include <TestSupport/Test.h>

// 텍스처 배율 시험의 IR이다(Docs/Design/TextureStreaming 5.7.6절). 좌표의 식을 짧게 만들고, 그
// 좌표로 텍스처를 읽는 머티리얼의 배율을 준다.
namespace material_sample_graph {

using namespace rocks;
using namespace rocks::material;

// 잰 배율의 자리에 쓰는 값이다: 재지 않음과 읽지 않음이다.
inline constexpr double Unmeasured = -1.0;
inline constexpr double NotSampled = -2.0;
// 식을 만들지 못했다(시험의 잘못이다).
inline constexpr double Broken = -3.0;

struct SampleGraph {
    SampleGraph() noexcept
        : builder(allocator), results(allocator), parameters(allocator), numbers(allocator),
          module(allocator), samples(allocator), factors(allocator) {
    }

    IrValueId Take(Result<IrValueId> made) noexcept {
        ready = ready && made.IsOk();
        return made ? made.Value() : IrValueId{0};
    }

    template <usize Count>
    IrValueId Float(const float (&values)[Count]) noexcept {
        return Take(builder.FloatConstant(values));
    }

    IrValueId Context(StringView name, uint8 components,
                      IrFrequency frequency = IrFrequency::Uniform,
                      Span<const IrValueId> arguments = {}) noexcept {
        const MaterialContextValue* found = FindMaterialContextValue(name);
        ready = ready && found != nullptr;
        const uint32 index =
            found != nullptr ? static_cast<uint32>(found - MaterialContextValues().Data()) : 0;
        return Take(builder.Extern(index, IrExternVariant::Current, IrFloat(components), frequency,
                                   arguments));
    }

    IrValueId Uv(uint32 channel = 0) noexcept {
        const uint32 index[] = {channel};
        const IrValueId arguments[] = {Take(builder.UIntConstant(index))};
        return Context("TexCoord", 2, IrFrequency::Pixel, arguments);
    }

    IrValueId Time() noexcept {
        return Context("Time", 1);
    }

    // 번호는 만든 순서와 같다(id가 커지는 순서다).
    IrValueId Vector(double x, double y, double z = 1.0, double w = 1.0) noexcept {
        MaterialParameterInfo info(allocator);
        info.type = MaterialParameterType::Vector;
        const double values[] = {x, y, z, w};
        IrParameter parameter;
        parameter.id = Guid{0x534d504cull, parameters.Size() + 1};
        parameter.kind = IrParameterKind::Vector;
        parameter.type = IrFloat(4);
        for (usize index = 0; index < 4; ++index) {
            info.defaults[index] = values[index];
        }

        ready = ready && numbers.TryPushBack(static_cast<uint32>(parameters.Size())) &&
                parameters.TryPushBack(Move(info));
        return Take(builder.Parameter(parameter));
    }

    template <usize Count>
    IrValueId Pick(IrValueId value, const uint8 (&components)[Count]) noexcept {
        return Take(builder.Swizzle(value, components));
    }

    // 파라미터 값의 성분 하나다.
    IrValueId Scalar(double value) noexcept {
        return Pick(Vector(value, 1.0), {0});
    }

    IrValueId Splat(IrValueId value, uint8 components = 2) noexcept {
        return Take(builder.Splat(value, components));
    }

    IrValueId Unary(IrOp op, IrValueId value) noexcept {
        return Take(builder.Unary(op, value));
    }

    IrValueId Binary(IrOp op, IrValueId left, IrValueId right) noexcept {
        return Take(builder.Binary(op, left, right));
    }

    IrValueId Append(IrValueId left, IrValueId right) noexcept {
        return Take(builder.Append(left, right));
    }

    // Rotator 노드의 식이다: 중심 0.5를 두고 angle만큼 돌린다.
    IrValueId Rotate(IrValueId value, IrValueId angle) noexcept {
        const IrValueId cosine = Unary(IrOp::Cos, angle);
        const IrValueId sine = Unary(IrOp::Sin, angle);
        const IrValueId center = Float({0.5f, 0.5f});
        const IrValueId centered = Binary(IrOp::Subtract, value, center);
        const IrValueId first = Binary(
            IrOp::Dot, Append(cosine, Binary(IrOp::Multiply, Float({-1.0f}), sine)), centered);
        const IrValueId second = Binary(IrOp::Dot, Append(sine, cosine), centered);
        return Binary(IrOp::Add, Append(first, second), center);
    }

    IrValueId Texture(uint64 id = 1, IrTextureKind kind = IrTextureKind::Texture2D) noexcept {
        IrTexture texture;
        texture.id = Guid{0x54455854ull, id};
        texture.kind = kind;
        texture.defaultAsset = texture.id;
        return Take(builder.Texture(texture, 0));
    }

    IrValueId Sample(IrValueId texture, IrValueId uv, IrTextureSampleDesc desc = {},
                     IrValueId first = NoIrValue, IrValueId second = NoIrValue) noexcept {
        return Take(builder.TextureSample(desc, texture, uv, first, second));
    }

    void Output(IrEntry entry, StringView slot, IrValueId value) noexcept {
        ready = ready && results.TryPushBack(IrResult{entry, slot, value});
    }

    // 출력에서 닿는 표본을 구한다.
    bool Find() noexcept {
        ready =
            ready && BuildIrModule(builder, results.View(), module) &&
            FindMaterialTextureSamples(module, samples, factors) &&
            ValidateMaterialTextureSamples(samples.View(), factors.View(), module.Textures().Size(),
                                           module.Parameters().Size());
        return ready;
    }

    double ScaleOf(const MaterialTextureSample& sample) const noexcept {
        if (sample.kind == MaterialTextureSampleKind::NotSampled) {
            return NotSampled;
        }

        return sample.kind == MaterialTextureSampleKind::Unmeasured
                   ? Unmeasured
                   : MaterialTextureSampleScale(sample, factors.View(), numbers.View(),
                                                parameters.View());
    }

    // 텍스처 하나를 uv로 읽는 머티리얼의 배율이다. 식을 만들지 못했으면 Broken이다.
    double Scale(IrValueId uv) noexcept {
        const uint8 components = ready ? builder.Value(uv).type.components : uint8{2};
        Output(IrEntry::Surface, "BaseColor",
               Sample(Texture(1, components == 3 ? IrTextureKind::Texture3D
                                                 : IrTextureKind::Texture2D),
                      uv));
        return Only();
    }

    // 표본이 하나인 머티리얼의 배율이다.
    double Only() noexcept {
        if (!Find() || samples.Size() != 1) {
            return Broken;
        }

        return ScaleOf(samples[0]);
    }

    SystemAllocator allocator;
    IrBuilder builder;
    Array<IrResult> results;
    Array<MaterialParameterInfo> parameters;
    Array<uint32> numbers;
    IrModule module;
    Array<MaterialTextureSample> samples;
    Array<MaterialTextureSampleFactor> factors;
    bool ready = true;
};

inline bool Near(double value, double expected) noexcept {
    const double difference = value - expected;
    return difference < 1.0e-5 && difference > -1.0e-5;
}

} // namespace material_sample_graph
