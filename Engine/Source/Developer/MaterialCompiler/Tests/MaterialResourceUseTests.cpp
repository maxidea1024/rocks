#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrLibrary.h>
#include <MaterialCompiler/MaterialResourceUse.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <TestSupport/Test.h>

// 번역한 머티리얼의 텍스처 조회와 큰 좌표 연산을 단계마다 세는 시험이다(Docs/Design/MaterialEditor
// 14.5절 MED97).
using namespace rocks;
using namespace rocks::material;

namespace material_resource_use_tests_file {

namespace {

constexpr IrType Float1Type{};
constexpr IrType Float2Type{.components = 2};
constexpr IrType Float4Type{.components = 4};
constexpr IrType Double3Type{.scalar = IrScalar::Double, .components = 3};

struct UseCase {
    // 문맥 값 name이다. 만들지 못하면 NoIrValue다.
    IrValueId Context(StringView name, IrType type, IrFrequency frequency,
                      Span<const IrValueId> arguments = {}) noexcept {
        const Span<const MaterialContextValue> table = MaterialContextValues();
        for (usize index = 0; index < table.Size(); ++index) {
            if (table[index].name == name) {
                auto value = builder.Extern(static_cast<uint32>(index), IrExternVariant::Current,
                                            type, frequency, arguments);
                return value ? value.Value() : NoIrValue;
            }
        }

        return NoIrValue;
    }

    // uv에서 텍스처 하나를 읽는다. 만들지 못하면 NoIrValue다.
    IrValueId Sample(IrValueId uv) noexcept {
        IrTexture texture;
        texture.id = Guid{0x55, 1};
        auto slot = builder.Texture(texture, 0);
        if (!slot) {
            return NoIrValue;
        }

        auto sampled = builder.SampledTexture(slot.Value(), IrSamplerSource::Own);
        if (!sampled) {
            return NoIrValue;
        }

        auto value = builder.TextureSample({}, sampled.Value(), uv, NoIrValue, NoIrValue);
        return value ? value.Value() : NoIrValue;
    }

    bool Count(Span<const IrResult> results, MaterialResourceUse& out) noexcept {
        IrModule module(allocator);
        if (!BuildIrModule(builder, results, module)) {
            return false;
        }

        auto use = CountMaterialResourceUse(module, allocator);
        out = use ? use.Value() : MaterialResourceUse{};
        return static_cast<bool>(use);
    }

    SystemAllocator allocator;
    IrBuilder builder{allocator};
};

uint32 Operations(const MaterialStageUse& stage, DoubleOperationKind kind) noexcept {
    return stage.doubleOperations[static_cast<usize>(kind)];
}

} // namespace

TEST(MaterialResourceUse_EmptyModule) {
    UseCase test;
    MaterialResourceUse use;
    REQUIRE(test.Count({}, use));
    CHECK(use == MaterialResourceUse{});
}

// 한 표본을 여러 결과가 써도 한 번이고, 정점과 픽셀은 따로 센다. 이전 프레임의 정점 값은 세지
// 않는다.
TEST(MaterialResourceUse_CountsLookupsPerStage) {
    UseCase test;
    const float zero[] = {0.0f, 0.0f};
    const float half[] = {0.5f, 0.5f};
    auto origin = test.builder.FloatConstant(zero);
    auto center = test.builder.FloatConstant(half);
    REQUIRE(origin && center);
    const IrValueId shared = test.Sample(origin.Value());
    const IrValueId previous = test.Sample(center.Value());
    REQUIRE(shared != NoIrValue && previous != NoIrValue && shared != previous);
    MaterialResourceUse use;
    const IrResult pixels[] = {{IrEntry::Surface, "BaseColor", shared},
                               {IrEntry::Surface, "Emissive", shared},
                               {IrEntry::VertexPrevious, "WorldPositionOffset", previous}};
    REQUIRE(test.Count(pixels, use));
    CHECK(use.pixel.textureLookups == 1 && use.vertex.textureLookups == 0);

    const IrResult both[] = {{IrEntry::Vertex, "WorldPositionOffset", shared},
                             {IrEntry::Surface, "BaseColor", shared}};
    REQUIRE(test.Count(both, use));
    CHECK(use.pixel.textureLookups == 1 && use.vertex.textureLookups == 1);
}

// 보간 값은 픽셀이 읽어도 정점에서 계산한다.
TEST(MaterialResourceUse_InterpolatedValuesRunInTheVertexShader) {
    UseCase test;
    const float zero[] = {0.0f, 0.0f};
    auto origin = test.builder.FloatConstant(zero);
    REQUIRE(origin);
    // 정점마다 다른 값이라야 보간한다.
    const IrValueId vertex = test.Context("VertexColor", Float4Type, IrFrequency::Vertex);
    const IrValueId sample = test.Sample(origin.Value());
    REQUIRE(vertex != NoIrValue && sample != NoIrValue);
    auto tinted = test.builder.Binary(IrOp::Multiply, sample, vertex);
    REQUIRE(tinted);
    auto interpolated = test.builder.Interpolate(tinted.Value());
    REQUIRE(interpolated);
    MaterialResourceUse use;
    const IrResult results[] = {{IrEntry::Surface, "BaseColor", interpolated.Value()}};
    REQUIRE(test.Count(results, use));
    CHECK(use.vertex.textureLookups == 1 && use.pixel.textureLookups == 0);
}

// 장면 버퍼 조회와 텍스처를 읽는 노이즈도 조회다. 버퍼 좌표를 바꾸기만 하는 값과 계산하는 노이즈는
// 아니다.
TEST(MaterialResourceUse_CountsSceneBuffersAndNoise) {
    UseCase test;
    const float zero[] = {0.0f, 0.0f};
    const float position[] = {1.0f, 2.0f, 3.0f};
    const float width[] = {1.0f};
    auto origin = test.builder.FloatConstant(zero);
    auto point = test.builder.FloatConstant(position);
    auto filter = test.builder.FloatConstant(width);
    REQUIRE(origin && point && filter);
    const IrValueId uvArgument[] = {origin.Value()};
    const IrValueId uv =
        test.Context("BufferUvFromViewportUv", Float2Type, IrFrequency::Pixel, uvArgument);
    REQUIRE(uv != NoIrValue);
    const IrValueId bufferUv[] = {uv};
    const IrValueId depth = test.Context("SceneDepthAt", Float1Type, IrFrequency::Pixel, bufferUv);
    const IrValueId noiseArguments[] = {point.Value(), filter.Value()};
    const uint64 lut[] = {0, 0, 0};
    const uint64 computed[] = {IrLibraryNoiseLastTextureFunction + 1, 0, 0};
    const uint32 function = static_cast<uint32>(IrLibraryFunction::Noise);
    auto textured = test.builder.Library(function, lut, Float1Type, noiseArguments);
    auto plain = test.builder.Library(function, computed, Float1Type, noiseArguments);
    REQUIRE(depth != NoIrValue && textured && plain);
    MaterialResourceUse use;
    const IrResult results[] = {{IrEntry::Surface, "Metallic", depth},
                                {IrEntry::Surface, "Roughness", textured.Value()},
                                {IrEntry::Surface, "Specular", plain.Value()}};
    REQUIRE(test.Count(results, use));
    CHECK(use.pixel.textureLookups == 2 && use.vertex.textureLookups == 0);
}

// 큰 좌표 연산은 종류마다 센다. 성분을 고르는 것과 상수는 연산이 아니다.
TEST(MaterialResourceUse_CountsDoubleOperations) {
    UseCase test;
    const double offset[] = {1.0, 2.0, 3.0};
    const IrValueId position = test.Context("WorldPosition", Double3Type, IrFrequency::Pixel);
    auto amount = test.builder.DoubleConstant(offset);
    REQUIRE(position != NoIrValue && amount);
    auto sum = test.builder.Binary(IrOp::Add, position, amount.Value());
    REQUIRE(sum);
    auto scaled = test.builder.Binary(IrOp::Multiply, sum.Value(), amount.Value());
    REQUIRE(scaled);
    auto wrapped = test.builder.Unary(IrOp::Frac, scaled.Value());
    REQUIRE(wrapped);
    auto narrow = test.builder.Convert(sum.Value(), IrScalar::Float);
    REQUIRE(narrow);
    MaterialResourceUse use;
    const IrResult results[] = {{IrEntry::Surface, "BaseColor", narrow.Value()},
                                {IrEntry::Surface, "Emissive", wrapped.Value()}};
    REQUIRE(test.Count(results, use));
    CHECK(Operations(use.pixel, DoubleOperationKind::Add) == 1);
    CHECK(Operations(use.pixel, DoubleOperationKind::MultiplyVectorVector) == 1);
    CHECK(Operations(use.pixel, DoubleOperationKind::Demote) == 1);
    CHECK(Operations(use.pixel, DoubleOperationKind::Promote) == 0);
    CHECK(use.vertex == MaterialStageUse{});
}

// 가상 텍스처 읽기는 페이지 테이블 하나와 layer마다 하나를 읽고, UV는 세계 위치에서 원점을 뺀다.
TEST(MaterialResourceUse_CountsVirtualTextureReads) {
    UseCase test;
    IrTexture ground;
    ground.id = Guid{0x55, 2};
    ground.kind = IrTextureKind::RuntimeVirtualTexture;
    ground.defaultAsset = ground.id;
    auto texture = test.builder.Texture(ground, 0);
    const IrValueId position = test.Context("WorldPosition", Double3Type, IrFrequency::Pixel);
    REQUIRE(texture && position != NoIrValue);
    auto uv = test.builder.VirtualTextureUv(texture.Value(), position, false);
    const float zeros[] = {0.0f, 0.0f, 0.0f, 0.0f};
    auto gradients = test.builder.FloatConstant(zeros);
    auto mip = test.builder.FloatConstant(Span<const float>(zeros, 1));
    REQUIRE(uv && gradients && mip);
    auto load = test.builder.VirtualTextureLoad(texture.Value(), uv.Value(), gradients.Value(),
                                                mip.Value(), 0, true, false);
    REQUIRE(load);
    auto first = test.builder.VirtualTextureSample(texture.Value(), load.Value(), 0);
    auto second = test.builder.VirtualTextureSample(texture.Value(), load.Value(), 1);
    REQUIRE(first && second);
    MaterialResourceUse use;
    const IrResult results[] = {{IrEntry::Surface, "BaseColor", first.Value()},
                                {IrEntry::Surface, "Emissive", second.Value()}};
    REQUIRE(test.Count(results, use));
    CHECK(use.pixel.textureLookups == 3);
    CHECK(Operations(use.pixel, DoubleOperationKind::Subtract) == 1);
}

} // namespace material_resource_use_tests_file
