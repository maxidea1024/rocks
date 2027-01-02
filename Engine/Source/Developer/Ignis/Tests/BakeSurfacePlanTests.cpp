// 표면 계획 시험이다(Docs/Design/Ignis 14.9.5절 "채널"·14.9.9절 "계획"): 채널 한 변, pass 나누기와
// 뿌리, lit 판정, clip·boost·평가기 옵션, 계약 위반, Volume 도메인.
#include "BakeSurfaceFixture.h"

using namespace rocks;
namespace bake_surface_plan_tests_file {

using namespace rocks::bake_surface;
using namespace rocks::bake_surface_test;
using namespace rocks::material;

namespace {

constexpr float Clip = 0.25f;

// 결과 여섯이 모두 있는 모듈이다(ShadingModel은 perLane일 때만).
void AddAllOutputs(SurfaceFixture& f, bool perLane) noexcept {
    f.Output(IrEntry::Surface, "BaseColor", f.Color(0.5f, 0.25f, 0.125f));
    f.Output(IrEntry::Surface, "Emissive", f.Color(1.0f, 2.0f, 4.0f));
    f.Output(IrEntry::Surface, "Normal", f.Color(0.0f, 0.5f, 1.0f));
    f.Output(IrEntry::Opacity, "Opacity", f.Float(0.5f));
    f.Output(IrEntry::OpacityMask, "OpacityMask", f.Float(0.75f));
    if (perLane) {
        f.Output(IrEntry::Surface, "ShadingModel",
                 f.UInt(static_cast<uint32>(ShadingModel::DefaultLit)));
    }
}

bool Has(IrValueId value) noexcept {
    return value != NoIrValue;
}

} // namespace

// 한 변: 2의 거듭제곱으로 올리고 [16, 2048]로 자른다.
TEST(BakeSurfacePlan_ChannelSize) {
    CHECK(BakeMaterialChannelSize(128, 1.0f) == 128);
    CHECK(BakeMaterialChannelSize(128, 0.5f) == 64);
    CHECK(BakeMaterialChannelSize(128, 3.0f) == 512);
    CHECK(BakeMaterialChannelSize(256, 3.0f) == 1024);
    CHECK(BakeMaterialChannelSize(128, 1.01f) == 256);
    CHECK(BakeMaterialChannelSize(128, 64.0f) == 2048);
    CHECK(BakeMaterialChannelSize(128, 0.1f) == 16);
    CHECK(BakeMaterialChannelSize(256, 0.0f) == 16);
}

// 재질 공간은 색 pass와 나머지 pass고, 한 변이 같아지면 하나다. 인스턴스 공간은 늘 하나다.
TEST(BakeSurfacePlan_Passes) {
    SurfaceFixture f;
    AddAllOutputs(f, false);
    f.traits.blendMode = BlendMode::Masked;
    REQUIRE(f.Build());
    CHECK(f.plan.channels == BakeChannelsOf(BakeBlendMode::Masked, false));
    REQUIRE(f.plan.passCount == 2);
    const BakeSurfacePass& color = f.plan.passes[0];
    CHECK(color.size == BakeColorChannelBaseSize);
    CHECK(color.channels.albedo && color.channels.emissive);
    CHECK(!color.channels.normal && !color.channels.opacity && !color.channels.transmission);
    CHECK(Has(color.roots.baseColor) && Has(color.roots.emissive));
    CHECK(!Has(color.roots.normal) && !Has(color.roots.opacityMask) && !Has(color.roots.opacity));
    const BakeSurfacePass& detail = f.plan.passes[1];
    CHECK(detail.size == BakeDetailChannelBaseSize);
    CHECK(detail.channels.normal && detail.channels.opacity);
    CHECK(!detail.channels.albedo && !detail.channels.emissive);
    CHECK(Has(detail.roots.normal) && Has(detail.roots.opacityMask));
    // Masked는 Opacity를 읽지 않는다.
    CHECK(!Has(detail.roots.opacity) && !Has(detail.roots.baseColor));

    f.settings.exportResolutionScale = 64.0f;
    auto large = f.Plan();
    REQUIRE(large.IsOk());
    CHECK(large.Value().passCount == 1);
    CHECK(large.Value().passes[0].size == 2048);
    CHECK(large.Value().passes[0].channels == large.Value().channels);

    auto instance = f.Plan(f.Instanced);
    REQUIRE(instance.IsOk());
    CHECK(instance.Value().passCount == 1);
    CHECK(instance.Value().passes[0].size == 0);
    CHECK(instance.Value().passes[0].channels == instance.Value().channels);
    CHECK(instance.Value().PassCountOf(true) == 1 && instance.Value().PassCountOf(false) == 0);
}

// 공간이 갈리는 조합은 재질 공간 pass 뒤에 인스턴스 공간 pass가 하나 온다(14.9.11절). blend mode가
// 쓰지 않는 채널은 무시한다.
TEST(BakeSurfacePlan_SplitSpaces) {
    SurfaceFixture f;
    AddAllOutputs(f, false);
    f.traits.blendMode = BlendMode::Masked;
    REQUIRE(f.BuildModule());
    BakeSurfaceChannelUse asked;
    asked.albedo = true;
    asked.transmission = true;
    auto made = f.Plan(asked);
    REQUIRE(made.IsOk());
    const BakeSurfacePlan& plan = made.Value();
    BakeSurfaceChannelUse albedo;
    albedo.albedo = true;
    CHECK(plan.instanceChannels == albedo);
    REQUIRE(plan.passCount == 3);
    CHECK(!plan.passes[0].isInstanced && plan.passes[0].size == BakeColorChannelBaseSize);
    CHECK(plan.passes[0].channels.emissive && !plan.passes[0].channels.albedo);
    CHECK(!plan.passes[1].isInstanced && plan.passes[1].size == BakeDetailChannelBaseSize);
    CHECK(plan.passes[1].channels.opacity && plan.passes[1].channels.normal);
    CHECK(plan.passes[2].isInstanced && plan.passes[2].size == 0);
    CHECK(plan.passes[2].channels == albedo);

    // 재질 공간에 남는 것이 세부 채널뿐이면 색 pass가 없다.
    asked.emissive = true;
    made = f.Plan(asked);
    REQUIRE(made.IsOk());
    REQUIRE(made.Value().passCount == 2);
    CHECK(made.Value().passes[0].size == BakeDetailChannelBaseSize);
    CHECK(made.Value().passes[1].isInstanced);
}

// 뿌리: 채널 식이 읽는 결과만 남긴다.
TEST(BakeSurfacePlan_NeededRoots) {
    struct Case {
        BlendMode blendMode;
        bool castShadowAsMasked;
        uint32 shadingModels;
        bool perLane;
        // 인스턴스 공간 pass 하나의 뿌리 있음이다.
        bool baseColor;
        bool emissive;
        bool normal;
        bool opacity;
        bool opacityMask;
    };

    const Case cases[] = {
        {BlendMode::Opaque, false, LitModels, false, true, true, true, false, false},
        // 집합 0은 DefaultLit이다. Unlit만이면 BaseColor를 읽지 않는다.
        {BlendMode::Opaque, false, 0, false, true, true, true, false, false},
        {BlendMode::Opaque, false, UnlitModels, false, false, true, true, false, false},
        {BlendMode::Opaque, false, LitModels | UnlitModels, true, true, true, true, false, false},
        {BlendMode::Masked, false, LitModels, false, true, true, true, false, true},
        {BlendMode::Translucent, false, LitModels, false, true, true, false, true, false},
        {BlendMode::Translucent, false, UnlitModels, false, false, true, false, true, false},
        // Masked 그림자여도 투과색을 읽는다(결정 IGD81).
        {BlendMode::Translucent, true, LitModels, false, true, true, false, true, false},
        // Modulate는 색 그대로라 불투명도를 읽지 않는다.
        {BlendMode::Modulate, false, LitModels, false, true, true, false, false, false},
        {BlendMode::Additive, false, LitModels, false, true, true, false, true, false},
    };
    for (const Case& item : cases) {
        SurfaceFixture f;
        AddAllOutputs(f, item.perLane);
        f.traits.blendMode = item.blendMode;
        f.settings.castShadowAsMasked = item.castShadowAsMasked;
        f.shadingModels = item.shadingModels;
        REQUIRE(f.Build(f.Instanced));
        const BakeSurfaceRoots& roots = f.plan.passes[0].roots;
        CHECK(Has(roots.baseColor) == item.baseColor);
        CHECK(Has(roots.emissive) == item.emissive);
        CHECK(Has(roots.normal) == item.normal);
        CHECK(Has(roots.opacity) == item.opacity);
        CHECK(Has(roots.opacityMask) == item.opacityMask);
        CHECK(Has(roots.shadingModel) == item.perLane);
        CHECK(f.plan.unlit == (item.shadingModels == UnlitModels));
        CHECK(f.plan.channels ==
              BakeChannelsOf(static_cast<BakeBlendMode>(item.blendMode), item.castShadowAsMasked));
    }
}

// 유효 속성과 굽기 설정이 그대로 옮겨지고, 통과 기준은 유한하다.
TEST(BakeSurfacePlan_Values) {
    SurfaceFixture f;
    AddAllOutputs(f, false);
    f.traits.blendMode = BlendMode::Masked;
    f.traits.twoSided = true;
    f.traits.opacityMaskClipValue = Clip;
    f.settings.diffuseBoost = 2.0f;
    f.settings.emissiveBoost = 3.0f;
    REQUIRE(f.Build());
    CHECK(f.plan.blendMode == BakeBlendMode::Masked);
    CHECK(f.plan.twoSided && !f.plan.castShadowAsMasked && !f.plan.constant);
    CHECK(f.plan.opacityClip == Clip);
    CHECK(f.plan.diffuseBoost == 2.0f && f.plan.emissiveBoost == 3.0f);
    CHECK(f.plan.options.signedNormal);

    f.traits.tangentSpaceNormal = false;
    f.traits.opacityMaskClipValue = Float16::FromBits(0x7e00).ToFloat();
    auto world = f.Plan();
    REQUIRE(world.IsOk());
    CHECK(!world.Value().options.signedNormal);
    CHECK(world.Value().opacityClip == 0.0f);

    f.traits.domain = MaterialDomain::DeferredDecal;
    f.traits.opacityMaskClipValue = Float16::FromBits(0x7c00).ToFloat();
    auto decal = f.Plan();
    REQUIRE(decal.IsOk());
    CHECK(decal.Value().options.signedNormal);
    CHECK(decal.Value().opacityClip == NumericLimits<float>::Max());
}

// 결과 형이 채널 규칙과 다르거나 모르는 blend mode면 InvalidArgument다.
TEST(BakeSurfacePlan_Contracts) {
    const auto errorOf = [](IrEntry entry, StringView slot, bool scalar) noexcept {
        SurfaceFixture f;
        f.Output(entry, slot, scalar ? f.Float(1.0f) : f.Color(1.0f, 1.0f, 1.0f));
        CHECK(f.BuildModule());
        auto made = f.Plan();
        return made ? ErrorCode::None : made.Error();
    };
    CHECK(errorOf(IrEntry::Surface, "BaseColor", false) == ErrorCode::None);
    CHECK(errorOf(IrEntry::Surface, "BaseColor", true) == ErrorCode::InvalidArgument);
    CHECK(errorOf(IrEntry::Surface, "Emissive", true) == ErrorCode::InvalidArgument);
    CHECK(errorOf(IrEntry::Surface, "Normal", true) == ErrorCode::InvalidArgument);
    CHECK(errorOf(IrEntry::Surface, "ShadingModel", true) == ErrorCode::InvalidArgument);
    CHECK(errorOf(IrEntry::Opacity, "Opacity", false) == ErrorCode::InvalidArgument);
    CHECK(errorOf(IrEntry::OpacityMask, "OpacityMask", false) == ErrorCode::InvalidArgument);
    // SurfaceOpacity 칸은 읽지 않는다(형이 무엇이든 관계없다).
    CHECK(errorOf(IrEntry::Surface, "SurfaceOpacity", false) == ErrorCode::None);

    SurfaceFixture f;
    AddAllOutputs(f, false);
    f.traits.blendMode = static_cast<BlendMode>(8);
    REQUIRE(f.BuildModule());
    auto made = f.Plan();
    CHECK((!made && made.Error() == ErrorCode::InvalidArgument));
}

// Volume 도메인은 평가하지 않는 투명한 표면이다.
TEST(BakeSurfacePlan_Volume) {
    SystemAllocator allocator;
    MaterialTraitsDesc traits;
    traits.domain = MaterialDomain::Volume;
    traits.blendMode = BlendMode::Additive;
    const BakeSurfacePlan plan = MakeBakeVolumeSurfacePlan(traits);
    CHECK(plan.constant);
    CHECK(plan.passCount == 1);
    BakeSurfaceChannels channels(allocator);
    REQUIRE(FillConstantBakeSurface(plan, channels).IsOk());
    CHECK(channels.transmission.size == 16);
    CHECK(SurfaceFixture::AllAre(channels.transmission, Vec3(1.0f, 1.0f, 1.0f)));
    CHECK(SurfaceFixture::AllAre(channels.emissive, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(SurfaceFixture::AllAre(channels.opacity, Vec3()));
    CHECK(!channels.albedo.IsPresent() && !channels.normal.IsPresent());
}

} // namespace bake_surface_plan_tests_file
