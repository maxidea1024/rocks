// 표면 평가 시험이다(Docs/Design/Ignis 14.9.5절 "채널"·14.9.9절 "평가 작업"): 채널
// 식(lit·Unlit·칸마다 다른 shading model, blend mode, boost, 담는 범위), texel 자리, 작업 나누기와
// 무관한 byte, 인스턴스 격자의 값·미분, 가는 chart, 정점 평가, 평가 실패.
#include "../Private/Surface/BakeSurfaceTexel.h"
#include "../Private/Surface/BakeSurfaceVertices.h"
#include "BakeSurfaceFixture.h"

#include <Core/Math/MathUtility.h>
#include <string.h>

using namespace rocks;
namespace bake_surface_evaluate_tests_file {

using namespace rocks::bake_surface;
using namespace rocks::bake_surface_test;
using namespace rocks::material;

namespace {

// 재질 공간 채널을 가장 작게 만드는 배율이다(색 16, 나머지 32).
constexpr float SmallScale = 0.1f;
constexpr uint32 ColorSide = 16;
constexpr uint32 MeshSide = 32;
// float16으로 담은 0–1 값의 오차다.
constexpr float StoredTolerance = 1.0e-3f;
constexpr float DerivativeTolerance = 1.0e-4f;

bool Near(float value, float expected, float tolerance = StoredTolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool SameValues(const BakeSurfaceImage& left, const BakeSurfaceImage& right) noexcept {
    return left.size == right.size && left.components == right.components &&
           left.values.Size() == right.values.Size() &&
           (left.values.IsEmpty() || memcmp(left.values.Data(), right.values.Data(),
                                            left.values.Size() * sizeof(uint16)) == 0);
}

} // namespace

// 담는 값: 유한 범위로 자르고 NaN은 0이다.
TEST(BakeSurfaceEvaluate_StoredValue) {
    const float infinity = Float16::FromBits(0x7c00).ToFloat();
    CHECK(StoredBakeChannelValue(1.0f) == 0x3c00);
    CHECK(StoredBakeChannelValue(-0.5f) == 0xb800);
    CHECK(StoredBakeChannelValue(1.0e30f) == 0x7bff);
    CHECK(StoredBakeChannelValue(infinity) == 0x7bff);
    CHECK(StoredBakeChannelValue(-infinity) == 0xfbff);
    CHECK(StoredBakeChannelValue(Float16::FromBits(0x7e00).ToFloat()) == 0);
}

// lit Opaque: albedo는 saturate, emissive는 max(0), 노멀은 그대로다. 굽기 배율은 채널에 들지
// 않는다.
TEST(BakeSurfaceEvaluate_OpaqueLit) {
    SurfaceFixture f;
    f.Output(IrEntry::Surface, "BaseColor", f.Color(0.5f, 2.0f, -1.0f));
    f.Output(IrEntry::Surface, "Emissive", f.Color(-1.0f, 0.5f, 70000.0f));
    f.Output(IrEntry::Surface, "Normal", f.Color(-0.5f, 0.25f, 2.0f));
    f.settings.exportResolutionScale = SmallScale;
    f.settings.diffuseBoost = 2.0f;
    f.settings.emissiveBoost = 4.0f;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    REQUIRE(f.EvaluateCanvas());
    CHECK(f.channels.albedo.size == ColorSide && f.channels.normal.size == ColorSide * 2);
    CHECK(SurfaceFixture::AllAre(f.channels.albedo, Vec3(0.5f, 1.0f, 0.0f)));
    CHECK(SurfaceFixture::AllAre(f.channels.emissive, Vec3(0.0f, 0.5f, 65504.0f)));
    CHECK(SurfaceFixture::AllAre(f.channels.normal, Vec3(-0.5f, 0.25f, 2.0f)));
    CHECK(!f.channels.opacity.IsPresent() && !f.channels.transmission.IsPresent());
}

// 결과가 없으면 UE 미연결 기본값이다. 뿌리가 하나도 없어도 평가한다.
TEST(BakeSurfaceEvaluate_MissingOutputs) {
    SurfaceFixture f;
    // 채널이 읽지 않는 결과 하나다.
    f.Output(IrEntry::Surface, "SurfaceOpacity", f.Float(0.25f));
    f.settings.exportResolutionScale = SmallScale;
    f.traits.blendMode = BlendMode::Masked;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    REQUIRE(f.EvaluateCanvas());
    CHECK(SurfaceFixture::AllAre(f.channels.albedo, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(SurfaceFixture::AllAre(f.channels.emissive, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(SurfaceFixture::AllAre(f.channels.normal, Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(SurfaceFixture::AllAre(f.channels.opacity, Vec3(1.0f, 0.0f, 0.0f)));
}

// 투과색: lerp(1, 색, 불투명도)이고 Modulate는 색 그대로다. lit 색은 saturate(BaseColor), Unlit
// 색은 자르지 않은 Emissive다.
TEST(BakeSurfaceEvaluate_Transmission) {
    struct Case {
        BlendMode blendMode;
        uint32 shadingModels;
        float opacity;
        Vec3 expected;
    };

    const Case cases[] = {
        {BlendMode::Translucent, LitModels, 0.5f, Vec3(0.75f, 1.0f, 0.5f)},
        {BlendMode::Translucent, LitModels, 0.0f, Vec3(1.0f, 1.0f, 1.0f)},
        // 불투명도는 0–1로 자른다.
        {BlendMode::Translucent, LitModels, 3.0f, Vec3(0.5f, 1.0f, 0.0f)},
        {BlendMode::Translucent, UnlitModels, 0.5f, Vec3(2.5f, 0.0f, 0.625f)},
        {BlendMode::Additive, LitModels, 0.5f, Vec3(0.75f, 1.0f, 0.5f)},
        {BlendMode::AlphaComposite, LitModels, 0.5f, Vec3(0.75f, 1.0f, 0.5f)},
        {BlendMode::AlphaHoldout, LitModels, 0.5f, Vec3(0.75f, 1.0f, 0.5f)},
        {BlendMode::TranslucentColoredTransmittance, LitModels, 0.5f, Vec3(0.75f, 1.0f, 0.5f)},
        {BlendMode::Modulate, LitModels, 0.5f, Vec3(0.5f, 1.0f, 0.0f)},
        {BlendMode::Modulate, UnlitModels, 0.5f, Vec3(4.0f, -1.0f, 0.25f)},
    };
    for (const Case& item : cases) {
        SurfaceFixture f;
        f.Output(IrEntry::Surface, "BaseColor", f.Color(0.5f, 2.0f, -1.0f));
        f.Output(IrEntry::Surface, "Emissive", f.Color(4.0f, -1.0f, 0.25f));
        f.Output(IrEntry::Opacity, "Opacity", f.Float(item.opacity));
        f.traits.blendMode = item.blendMode;
        f.shadingModels = item.shadingModels;
        f.settings.exportResolutionScale = SmallScale;
        // boost는 어느 채널에도 들어가지 않는다.
        f.settings.diffuseBoost = 8.0f;
        f.settings.emissiveBoost = 2.0f;
        REQUIRE(f.Build(BakeMaterialSpace::Material));
        REQUIRE(f.EvaluateCanvas());
        CHECK(SurfaceFixture::AllAre(f.channels.transmission, item.expected));
        CHECK(SurfaceFixture::AllAre(f.channels.emissive, Vec3(4.0f, 0.0f, 0.25f)));
        // 하늘 capture가 합성에 쓰는 opacity다. Modulate는 쓰지 않는다.
        CHECK(f.channels.opacity.IsPresent() == (item.blendMode != BlendMode::Modulate));
        if (f.channels.opacity.IsPresent()) {
            const float opacity = math::Clamp(item.opacity, 0.0f, 1.0f);
            CHECK(SurfaceFixture::AllAre(f.channels.opacity, Vec3(opacity, 0.0f, 0.0f)));
        }

        CHECK(!f.channels.albedo.IsPresent() && !f.channels.normal.IsPresent());
    }
}

// opacity 채널: Masked는 자르지 않은 OpacityMask, Masked 그림자는 saturate(Opacity)다. Masked
// 그림자인 반투명은 transmission도 담는다(결정 IGD81).
TEST(BakeSurfaceEvaluate_OpacityChannel) {
    const auto opacityOf = [](BlendMode blendMode, float opacity, float mask) noexcept {
        SurfaceFixture f;
        f.Output(IrEntry::Opacity, "Opacity", f.Float(opacity));
        f.Output(IrEntry::OpacityMask, "OpacityMask", f.Float(mask));
        f.traits.blendMode = blendMode;
        f.settings.castShadowAsMasked = blendMode != BlendMode::Masked;
        f.settings.exportResolutionScale = SmallScale;
        const bool evaluated = f.Build(BakeMaterialSpace::Material) && f.EvaluateCanvas();
        CHECK(evaluated);
        CHECK(f.channels.transmission.IsPresent() == (blendMode != BlendMode::Masked));
        return evaluated ? SurfaceFixture::At(f.channels.opacity, 7) : -100.0f;
    };
    CHECK(opacityOf(BlendMode::Masked, 0.5f, -2.0f) == -2.0f);
    CHECK(opacityOf(BlendMode::Masked, 0.5f, 3.0f) == 3.0f);
    CHECK(opacityOf(BlendMode::Translucent, 0.5f, 3.0f) == 0.5f);
    CHECK(opacityOf(BlendMode::Translucent, 3.0f, 0.5f) == 1.0f);
    CHECK(opacityOf(BlendMode::Translucent, -3.0f, 0.5f) == 0.0f);
}

// 칸마다 다른 shading model: Unlit 칸만 albedo가 0이다. texel마다 자기 자리의 값을 담는다.
TEST(BakeSurfaceEvaluate_PerTexel) {
    constexpr uint32 Split = 6;
    SurfaceFixture f;
    const IrValueId texel = f.Texel();
    const uint8 x[] = {0};
    const IrValueId unlit = f.Binary(IrOp::LessThan, f.Take(f.builder.Swizzle(texel, x)),
                                     f.Float(static_cast<float>(Split)));
    f.Output(IrEntry::Surface, "ShadingModel",
             f.Take(f.builder.Select(unlit, f.UInt(static_cast<uint32>(ShadingModel::Unlit)),
                                     f.UInt(static_cast<uint32>(ShadingModel::DefaultLit)))));
    const float scale[] = {1.0f / 32.0f, 1.0f / 32.0f};
    const IrValueId color =
        f.Widen(f.Binary(IrOp::Multiply, texel, f.Take(f.builder.FloatConstant(scale))));
    f.Output(IrEntry::Surface, "BaseColor", color);
    f.Output(IrEntry::Surface, "Emissive", color);
    f.shadingModels = LitModels | UnlitModels;
    f.settings.exportResolutionScale = SmallScale;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    REQUIRE(f.EvaluateCanvas());
    for (uint32 element = 0; element < ColorSide * ColorSide; ++element) {
        const float u = (static_cast<float>(element % ColorSide) + 0.5f) / 32.0f;
        const float v = (static_cast<float>(element / ColorSide) + 0.5f) / 32.0f;
        const bool dark = element % ColorSide < Split;
        CHECK(SurfaceFixture::At(f.channels.albedo, element, 0) == (dark ? 0.0f : u));
        CHECK(SurfaceFixture::At(f.channels.albedo, element, 1) == (dark ? 0.0f : v));
        CHECK(SurfaceFixture::At(f.channels.emissive, element, 0) == u);
        CHECK(SurfaceFixture::At(f.channels.emissive, element, 1) == v);
    }
}

// 투과색도 칸마다 고른다: Unlit 칸은 Emissive, lit 칸은 BaseColor다. 투과 채널은 세부 크기(색의 두
// 배)로 굽는다.
TEST(BakeSurfaceEvaluate_PerTexelTransmission) {
    constexpr uint32 Split = 6;
    constexpr uint32 DetailSide = ColorSide * 2;
    SurfaceFixture f;
    const uint8 x[] = {0};
    const IrValueId unlit = f.Binary(IrOp::LessThan, f.Take(f.builder.Swizzle(f.Texel(), x)),
                                     f.Float(static_cast<float>(Split)));
    f.Output(IrEntry::Surface, "ShadingModel",
             f.Take(f.builder.Select(unlit, f.UInt(static_cast<uint32>(ShadingModel::Unlit)),
                                     f.UInt(static_cast<uint32>(ShadingModel::DefaultLit)))));
    const float lit[] = {0.5f, 0.25f, 0.0f};
    const float glow[] = {0.25f, 0.0f, 2.0f};
    f.Output(IrEntry::Surface, "BaseColor", f.Color(lit[0], lit[1], lit[2]));
    f.Output(IrEntry::Surface, "Emissive", f.Color(glow[0], glow[1], glow[2]));
    f.Output(IrEntry::Opacity, "Opacity", f.Float(1.0f));
    f.traits.blendMode = BlendMode::Translucent;
    f.shadingModels = LitModels | UnlitModels;
    f.settings.exportResolutionScale = SmallScale;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    REQUIRE(f.EvaluateCanvas());
    REQUIRE(f.channels.transmission.size == DetailSide);
    for (uint32 element = 0; element < DetailSide * DetailSide; ++element) {
        const float* expected = element % DetailSide < Split ? glow : lit;
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(SurfaceFixture::At(f.channels.transmission, element, component) ==
                  expected[component]);
        }
    }
}

// 재질 공간의 UV0은 texel 중심 ÷ 한 변이다. 묶음을 어떻게 나눠도 byte가 같다.
TEST(BakeSurfaceEvaluate_CanvasUvAndTaskSplit) {
    SurfaceFixture f;
    f.Output(IrEntry::Surface, "BaseColor", f.Widen(f.Uv0()));
    f.Output(IrEntry::Surface, "Normal", f.Widen(f.Uv0()));
    f.settings.exportResolutionScale = SmallScale;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    REQUIRE(f.EvaluateCanvas());
    for (uint32 element = 0; element < ColorSide * ColorSide; ++element) {
        const float u = (static_cast<float>(element % ColorSide) + 0.5f) / ColorSide;
        const float v = (static_cast<float>(element / ColorSide) + 0.5f) / ColorSide;
        CHECK(Near(SurfaceFixture::At(f.channels.albedo, element, 0), u));
        CHECK(Near(SurfaceFixture::At(f.channels.albedo, element, 1), v));
    }

    BakeSurfaceChannels whole = Move(f.channels);
    const uint32 splits[] = {1, 3};
    for (const uint32 split : splits) {
        f.channels = BakeSurfaceChannels(f.supply.allocator);
        REQUIRE(f.EvaluateCanvas(split));
        CHECK(SameValues(f.channels.albedo, whole.albedo));
        CHECK(SameValues(f.channels.normal, whole.normal));
    }
}

// 인스턴스 격자: 라이트맵 UV 사각형 안 texel만 값이 있고 UV0은 보간 값이다. 미분은 삼각형 경계와
// chart 가장자리 quad에서도 같다(quad 네 칸이 한 삼각형의 외삽).
TEST(BakeSurfaceEvaluate_InstanceGrid) {
    SurfaceFixture f;
    const IrValueId uv = f.Uv0();
    f.Output(IrEntry::Surface, "BaseColor", f.Widen(uv));
    f.Output(IrEntry::Surface, "Emissive", f.Widen(f.Take(f.builder.Unary(IrOp::Ddx, uv))));
    REQUIRE(f.Build(BakeMaterialSpace::Instance));
    REQUIRE(f.EvaluateMesh(MeshSide));
    for (uint32 element = 0; element < MeshSide * MeshSide; ++element) {
        const uint32 x = element % MeshSide;
        const uint32 y = element / MeshSide;
        const bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
        CHECK((f.grid.owners[element] != NoBakeTexelOwner) == inside);
        const float u = inside ? (static_cast<float>(x) - 7.5f) / 16.0f : 0.0f;
        const float v = inside ? (static_cast<float>(y) - 7.5f) / 16.0f : 0.0f;
        CHECK(Near(SurfaceFixture::At(f.channels.albedo, element, 0), u));
        CHECK(Near(SurfaceFixture::At(f.channels.albedo, element, 1), v));
        CHECK(Near(SurfaceFixture::At(f.channels.emissive, element, 0), inside ? 0.0625f : 0.0f,
                   DerivativeTolerance));
        CHECK(Near(SurfaceFixture::At(f.channels.emissive, element, 1), 0.0f, DerivativeTolerance));
    }
}

// 한 texel보다 가는 chart: 보수적으로 덮은 texel의 값은 삼각형 위의 값이다(크게 외삽하지 않는다).
TEST(BakeSurfaceEvaluate_ThinChart) {
    SurfaceFixture f;
    // 라이트맵 사각형을 X 9.6–9.9 texel로 좁힌다(texel 중심 9.5를 지나지 않는다).
    constexpr float Left = 9.6f / MeshSide;
    constexpr float Right = 9.9f / MeshSide;
    Vec2* lightmap = f.supply.texCoords + bake_material_test::SupplyVertices;
    lightmap[0].x = Left;
    lightmap[1].x = Right;
    lightmap[2].x = Right;
    lightmap[3].x = Left;
    f.Output(IrEntry::Surface, "BaseColor", f.Widen(f.Uv0()));
    REQUIRE(f.Build(BakeMaterialSpace::Instance));
    REQUIRE(f.EvaluateMesh(MeshSide));
    uint32 owned = 0;
    for (uint32 element = 0; element < MeshSide * MeshSide; ++element) {
        const uint32 y = element / MeshSide;
        const bool inside = element % MeshSide == 9 && y >= 8 && y < 24;
        CHECK((f.grid.owners[element] != NoBakeTexelOwner) == inside);
        if (!inside) {
            continue;
        }

        ++owned;
        // 가장 가까운 점은 왼쪽 끝(u 0) 근처이고 v는 texel 높이다(대각선 삼각형은 한 texel 안쪽).
        const float u = SurfaceFixture::At(f.channels.albedo, element, 0);
        const float v = SurfaceFixture::At(f.channels.albedo, element, 1);
        CHECK((u >= -StoredTolerance && u <= 1.0f + StoredTolerance));
        CHECK(Near(v, (static_cast<float>(y) - 7.5f) / 16.0f, 1.0f / 16.0f));
    }

    CHECK(owned == 16);
}

// 정점 평가: section이 쓰는 정점 자리에만 정점 값을 담는다. 마지막 묶음은 64보다 적을 수 있다.
TEST(BakeSurfaceEvaluate_Vertices) {
    constexpr uint32 Vertices = 72;
    constexpr uint32 Skipped = 3;
    SurfaceFixture f;
    uint32 indices[Vertices] = {};
    Vec3 positions[Vertices];
    Vec3 normals[Vertices];
    Vec3 tangents[Vertices];
    float signs[Vertices] = {};
    Vec2 uvs[Vertices];
    for (uint32 vertex = 0; vertex < Vertices; ++vertex) {
        indices[vertex] = vertex;
        normals[vertex] = Vec3(0.0f, 0.0f, 1.0f);
        tangents[vertex] = Vec3(1.0f, 0.0f, 0.0f);
        signs[vertex] = 1.0f;
        uvs[vertex] = Vec2(static_cast<float>(vertex) / 128.0f, 0.5f);
    }

    f.supply.mesh.indices = indices;
    f.supply.mesh.positions = positions;
    f.supply.mesh.normals = normals;
    f.supply.mesh.tangents = tangents;
    f.supply.mesh.binormalSigns = signs;
    f.supply.mesh.texCoordChannels = 1;
    f.supply.mesh.texCoords = uvs;
    f.supply.mesh.colors = Span<const Vec4>();
    f.Output(IrEntry::Surface, "BaseColor", f.Widen(f.Uv0()));
    REQUIRE(f.Build(BakeMaterialSpace::Instance));

    BakeGridGeometry geometry;
    geometry.indices = indices;
    geometry.firstTriangle = 1;
    geometry.triangleCount = Vertices / 3 - 1;
    Array<uint32> used(f.supply.allocator);
    REQUIRE(CollectBakeSurfaceVertices(geometry, Vertices, used).IsOk());
    REQUIRE(used.Size() == Vertices - Skipped);
    REQUIRE(PrepareBakeSurfaceChannels(f.plan.passes[0].channels, Vertices, Vertices, f.channels)
                .IsOk());
    BakeSurfaceEvaluation evaluation = f.Evaluation(0, 1, geometry, true);
    evaluation.vertices = used.View();
    CHECK(BakeSurfaceBatchCount(evaluation) == 2);
    REQUIRE(f.EvaluateAll(evaluation, 1));
    CHECK(f.channels.albedo.size == Vertices);
    for (uint32 vertex = 0; vertex < Vertices; ++vertex) {
        const bool present = vertex >= Skipped;
        CHECK(SurfaceFixture::At(f.channels.albedo, vertex, 0) == (present ? uvs[vertex].x : 0.0f));
        CHECK(SurfaceFixture::At(f.channels.albedo, vertex, 1) == (present ? 0.5f : 0.0f));
    }
}

// 평가 실패는 오류가 아니라 (묶음, 값)이다. 맡은 묶음 가운데 가장 앞에서 멈춘다.
TEST(BakeSurfaceEvaluate_Failure) {
    SurfaceFixture f;
    // 재질 공간에는 인스턴스 값이 없다.
    f.Output(IrEntry::Surface, "BaseColor", f.Context("ObjectBounds", IrFrequency::Instance));
    f.settings.exportResolutionScale = SmallScale;
    REQUIRE(f.Build(BakeMaterialSpace::Material));
    const BakeGridGeometry canvas = BakeCanvasGeometry();
    REQUIRE(CoverBakeSurfaceGrid(canvas, ColorSide, false, f.grid).IsOk());
    REQUIRE(PrepareBakeSurfaceChannels(f.plan.passes[0].channels, ColorSide, ColorSide * ColorSide,
                                       f.channels)
                .IsOk());
    const BakeSurfaceEvaluation evaluation = f.Evaluation(0, ColorSide, canvas, false);
    // 평가 72개는 묶음 다섯이다.
    CHECK(BakeSurfaceBatchCount(evaluation) == 5);
    auto failed = EvaluateBakeSurfaceBatches(f.supply.allocator, evaluation, 2, 3);
    REQUIRE((failed.IsOk() && failed.Value().HasValue()));
    const BakeSurfaceFailure failure = failed.Value().Value();
    CHECK(failure.batch == 2);
    REQUIRE(failure.value < f.module.Values().Size());
    CHECK(f.module.Values()[failure.value].op == IrOp::Extern);

    auto none = EvaluateBakeSurfaceBatches(f.supply.allocator, evaluation, 0, 0);
    CHECK((none.IsOk() && !none.Value().HasValue()));
}

} // namespace bake_surface_evaluate_tests_file
