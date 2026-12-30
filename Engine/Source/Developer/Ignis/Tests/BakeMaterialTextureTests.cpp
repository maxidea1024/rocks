// 머티리얼 텍스처 연산 시험이다(Docs/Design/Ignis 14.9.7절 "텍스처" — CPU 단독): 훑기(닿은
// slot·크기만 읽는 slot·미분·외부 텍스처·decal), 평가기(mip 방식·정점 묶음·샘플 종류·gather·공급
// 계약).
#include "../Private/Material/BakeMaterialScan.h"
#include "../Private/Texture/BakeTexture.h"
#include "../Private/Texture/BakeTextureMip.h"
#include "BakeMaterialEvalFixture.h"

#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

using namespace rocks;
namespace bake_material_texture_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;
using rocks::bake_texture::BakeTexture;
using rocks::bake_texture::BakeTextureFilter;
using rocks::bake_texture::BakeTextureMip;

namespace {

constexpr uint64 TextureHigh = 0x49474e5445580000ull;
constexpr uint32 Side = BakeMaterialGridSide;
constexpr uint32 PositionWidth = 3;
// 한 변 4 텍스처에서 픽셀마다 texel 둘을 건너뛰는 좌표 간격이다(λ = 1).
constexpr float TwoTexelStep = 0.5f;

IrTextureSampleDesc Desc(IrTextureMipMode mode,
                         IrTextureGather gather = IrTextureGather::None) noexcept {
    IrTextureSampleDesc desc;
    desc.samplerType = static_cast<uint8>(SamplerType::LinearColor);
    desc.mipMode = mode;
    desc.gather = gather;
    return desc;
}

IrValueId Slot(EvalFixture& f, uint64 number,
               IrTextureKind kind = IrTextureKind::Texture2D) noexcept {
    IrTexture texture;
    texture.id = Guid{TextureHigh, number};
    texture.defaultAsset = texture.id;
    texture.kind = kind;
    return f.Take(f.builder.Texture(texture, static_cast<uint8>(SamplerType::LinearColor)));
}

IrValueId Sample(EvalFixture& f, const IrTextureSampleDesc& desc, IrValueId texture, IrValueId uv,
                 IrValueId first = NoIrValue) noexcept {
    return f.Take(f.builder.TextureSample(desc, texture, uv, first, NoIrValue));
}

IrValueId ConstantUv(EvalFixture& f) noexcept {
    const float components[] = {0.25f, 0.75f};
    return f.Take(f.builder.FloatConstant(components));
}

// 칸마다 uv = (x, y) × step인 Pixel 입력이다.
struct GridUv {
    uint32 words[BakeMaterialLanes * PositionWidth] = {};

    IrValueId Install(EvalFixture& f, float step) noexcept {
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            words[lane * PositionWidth] = Bits(static_cast<float>(lane % Side) * step);
            words[lane * PositionWidth + 1] = Bits(static_cast<float>(lane / Side) * step);
        }

        f.inputs.Set("LocalPosition", words, PositionWidth, BakeMaterialLanes);
        constexpr uint8 Plane[] = {0, 1};
        return f.Swizzle(f.Input("LocalPosition", IrFloat(3), IrFrequency::Pixel), Plane);
    }
};

// 한 변 4·2·1인 mip이 각각 color × (수준 + 1)인 텍스처다(점 filter).
bool MakeChain(BakeTexture& texture, const LinearColor& color) noexcept {
    texture.sampler.filter = BakeTextureFilter::Point;
    uint32 size = 4;
    for (uint32 level = 0; level < 3; ++level) {
        BakeTextureMip mip;
        mip.sizeX = size;
        mip.sizeY = size;
        mip.firstTexel = texture.texels.Size();
        if (!texture.mips.TryPushBack(mip)) {
            return false;
        }

        const float scale = static_cast<float>(level + 1);
        for (uint32 texel = 0; texel < size * size; ++texel) {
            if (!texture.texels.TryPushBack(LinearColor(color.r * scale, color.g * scale,
                                                        color.b * scale, color.a * scale))) {
                return false;
            }
        }

        size /= 2;
    }

    return true;
}

bool Scan(EvalFixture& f, BakeMaterialScan& scan) noexcept {
    return f.BuildModule(Span<const IrValueId>()) &&
           ScanBakeMaterial(f.module, MaterialTraitsDesc{}, f.table, scan).IsOk();
}

const IrTexture& SlotOf(const EvalFixture& f, const BakeScanTexture& texture) noexcept {
    return f.module.Textures()[texture.slot];
}

} // namespace

// 닿은 slot만 남고, 크기만 읽는 slot은 표본이 거짓이다. 굽지 않는 결과의 텍스처는 남지 않는다.
TEST(BakeMaterialTexture_ScanSlots) {
    EvalFixture f;
    const IrValueId level = f.Float(0.0f);
    const IrValueId sampled =
        Sample(f, Desc(IrTextureMipMode::Level), Slot(f, 1), ConstantUv(f), level);
    f.Extra(IrEntry::Surface, "BaseColor", sampled);
    f.Extra(IrEntry::Surface, "Emissive", f.Take(f.builder.TextureSize(Slot(f, 2), false)));
    f.Extra(IrEntry::Surface, "Unused",
            Sample(f, Desc(IrTextureMipMode::Level), Slot(f, 3), ConstantUv(f), level));
    BakeMaterialScan scan(f.allocator);
    REQUIRE(Scan(f, scan));
    CHECK(!scan.contract.HasValue() && !scan.derivative.HasValue());
    CHECK(scan.unsupported.IsEmpty());
    REQUIRE(scan.textures.Size() == 2);
    REQUIRE(scan.sizedTextures.Size() == 1);
    for (const BakeScanTexture& texture : scan.textures) {
        const Guid id = SlotOf(f, texture).id;
        const bool first = id == Guid{TextureHigh, 1};
        CHECK(first || id == (Guid{TextureHigh, 2}));
        CHECK(texture.sampled == first);
        CHECK(first || scan.sizedTextures[0] == texture.slot);
    }
}

// quad 미분을 쓰는 표본은 Implicit과 Bias다(Level·gather는 아니다).
TEST(BakeMaterialTexture_ScanDerivative) {
    const struct {
        IrTextureMipMode mode;
        IrTextureGather gather;
        bool derivative;
    } cases[] = {{IrTextureMipMode::Implicit, IrTextureGather::None, true},
                 {IrTextureMipMode::Bias, IrTextureGather::None, true},
                 {IrTextureMipMode::Level, IrTextureGather::None, false},
                 {IrTextureMipMode::Implicit, IrTextureGather::Red, false}};
    for (const auto& item : cases) {
        EvalFixture f;
        const bool operand =
            item.mode == IrTextureMipMode::Bias || item.mode == IrTextureMipMode::Level;
        f.Extra(IrEntry::Surface, "BaseColor",
                Sample(f, Desc(item.mode, item.gather), Slot(f, 1), ConstantUv(f),
                       operand ? f.Float(0.0f) : NoIrValue));
        BakeMaterialScan scan(f.allocator);
        REQUIRE(Scan(f, scan));
        CHECK(scan.derivative.HasValue() == item.derivative);
        CHECK(scan.textures.Size() == 1 && scan.textures[0].sampled);
    }
}

// sparse volume texture 표본은 노드마다 미지원 하나(IGN005 — SparseVolumeTileData)이고 slot을
// 남기지 않는다(결정 IGD77).
TEST(BakeMaterialTexture_ScanRejectsSparseVolume) {
    EvalFixture f;
    IrTexture smoke;
    smoke.id = Guid{TextureHigh, 1};
    smoke.defaultAsset = smoke.id;
    smoke.kind = IrTextureKind::SparseVolumeTexture;
    const IrValueId texture = f.Take(f.builder.Texture(smoke, 0));
    const float zeros[MaxIrComponents] = {};
    const IrValueId uvw = f.Take(f.builder.FloatConstant(Span<const float>(zeros, 3)));
    const IrValueId extra = f.Take(f.builder.FloatConstant(Span<const float>(zeros, 4)));
    const IrValueId mip = f.Take(f.builder.SparseVolumeMipLevel(texture, uvw, uvw, extra));
    const IrValueId lower =
        f.Take(f.builder.SparseVolumePageTable(texture, uvw, mip, IrAddressModeMirror, false));
    const IrValueId upper =
        f.Take(f.builder.SparseVolumePageTable(texture, uvw, mip, IrAddressModeMirror, true));
    const IrValueId combined = f.Take(f.builder.SparseVolumeCombine(
        f.Take(f.builder.SparseVolumeTileData(texture, lower, 0, false)),
        f.Take(f.builder.SparseVolumeTileData(texture, upper, 0, true)), mip));
    f.Extra(IrEntry::Surface, "BaseColor", combined);
    BakeMaterialScan scan(f.allocator);
    REQUIRE(Scan(f, scan));
    CHECK(scan.textures.IsEmpty());
    CHECK(!scan.contract.HasValue());
    REQUIRE(scan.unsupported.Size() == 1);
    CHECK(scan.unsupported[0].op == IrOp::SparseVolumeTileData);
}

// 외부(미디어) 텍스처는 미지원(IGN005)이고 slot을 남기지 않는다. decal 표본은 계약 위반이다.
TEST(BakeMaterialTexture_ScanRejected) {
    {
        EvalFixture f;
        f.Extra(IrEntry::Surface, "BaseColor",
                Sample(f, Desc(IrTextureMipMode::Implicit), Slot(f, 1, IrTextureKind::External),
                       ConstantUv(f)));
        BakeMaterialScan scan(f.allocator);
        REQUIRE(Scan(f, scan));
        CHECK(scan.textures.IsEmpty());
        CHECK(!scan.contract.HasValue());
        REQUIRE(scan.unsupported.Size() == 1);
        CHECK(scan.unsupported[0].op == IrOp::Texture);
    }

    EvalFixture f;
    IrTextureSampleDesc decal = Desc(IrTextureMipMode::Implicit);
    decal.decal = true;
    f.Extra(IrEntry::Surface, "BaseColor", Sample(f, decal, Slot(f, 1), ConstantUv(f)));
    BakeMaterialScan scan(f.allocator);
    REQUIRE(Scan(f, scan));
    REQUIRE(scan.contract.HasValue());
    CHECK(scan.contract.Value().op == IrOp::TextureSample);
}

// mip 방식: 격자 묶음은 quad 미분의 수준(λ = 1), Bias는 더하고, Level은 그 값, gather는 mip 0이다.
// 정점 묶음에는 quad가 없어 Implicit이 0이다.
TEST(BakeMaterialTexture_EvaluateMipModes) {
    EvalFixture f;
    BakeTexture texture(f.allocator);
    REQUIRE(MakeChain(texture, LinearColor(1.0f, 10.0f, 100.0f, 1000.0f)));
    const BakeTexture* textures[] = {&texture};
    f.inputs.textures = textures;
    GridUv grid;
    const IrValueId uv = grid.Install(f, TwoTexelStep);
    const IrValueId slot = Slot(f, 1);
    const IrValueId one = f.Float(1.0f);
    const IrValueId outputs[] = {
        Sample(f, Desc(IrTextureMipMode::Implicit), slot, uv),
        Sample(f, Desc(IrTextureMipMode::Bias), slot, uv, one),
        Sample(f, Desc(IrTextureMipMode::Bias), slot, uv, f.Float(-20.0f)),
        Sample(f, Desc(IrTextureMipMode::Level), slot, uv, f.Float(2.0f)),
        Sample(f, Desc(IrTextureMipMode::Implicit, IrTextureGather::Green), slot, uv)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.module.Textures().Size() == 1);
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    const uint32 probes[] = {0u, 9u, 63u};
    for (const uint32 lane : probes) {
        CHECK(f.Value(0, lane, 0) == 2.0f && f.Value(0, lane, 3) == 2000.0f);
        CHECK(f.Value(1, lane, 0) == 3.0f);
        CHECK(f.Value(2, lane, 0) == 1.0f);
        CHECK(f.Value(3, lane, 0) == 3.0f);
        for (uint32 component = 0; component < 4; ++component) {
            CHECK(f.Value(4, lane, component) == 10.0f);
        }
    }

    constexpr uint32 VertexLanes = 8;
    REQUIRE(f.Run(VertexLanes, BakeMaterialBatchKind::Vertex).IsOk());
    for (uint32 lane = 0; lane < VertexLanes; ++lane) {
        CHECK(f.Value(0, lane, 0) == 1.0f);
        CHECK(f.Value(1, lane, 0) == 2.0f);
        CHECK(f.Value(3, lane, 0) == 3.0f);
        CHECK(f.Value(4, lane, 0) == 10.0f);
    }
}

// 샘플 종류: 단일 채널 종류는 r을 펴고, Normal은 z를 되살리고, 나머지는 그대로다. 가상 종류는
// 대응하는 일반 종류와 같다.
TEST(BakeMaterialTexture_EvaluateSamplerTypes) {
    const LinearColor stored(0.75f, 0.5f, 0.25f, 0.125f);
    const LinearColor replicated(0.75f, 0.75f, 0.75f, 0.75f);
    // x = 0.5, y = 0, z = sqrt(0.75)다.
    const LinearColor normal(0.5f, 0.0f, 0.8660254f, 1.0f);
    const struct {
        SamplerType type;
        LinearColor expected;
    } cases[] = {{SamplerType::Color, stored},
                 {SamplerType::Grayscale, replicated},
                 {SamplerType::Alpha, replicated},
                 {SamplerType::Normal, normal},
                 {SamplerType::Masks, stored},
                 {SamplerType::DistanceFieldFont, replicated},
                 {SamplerType::LinearColor, stored},
                 {SamplerType::LinearGrayscale, replicated},
                 {SamplerType::Data, stored},
                 {SamplerType::VirtualColor, stored},
                 {SamplerType::VirtualGrayscale, replicated},
                 {SamplerType::VirtualAlpha, replicated},
                 {SamplerType::VirtualNormal, normal},
                 {SamplerType::VirtualMasks, stored},
                 {SamplerType::VirtualLinearColor, stored},
                 {SamplerType::VirtualLinearGrayscale, replicated}};
    for (const auto& item : cases) {
        EvalFixture f;
        BakeTexture texture(f.allocator);
        REQUIRE(MakeChain(texture, stored));
        const BakeTexture* textures[] = {&texture};
        f.inputs.textures = textures;
        IrTextureSampleDesc desc = Desc(IrTextureMipMode::Level);
        desc.samplerType = static_cast<uint8>(item.type);
        const IrValueId outputs[] = {Sample(f, desc, Slot(f, 1), ConstantUv(f), f.Float(0.0f))};
        REQUIRE(f.Build(outputs));
        REQUIRE(f.Run(1).IsOk());
        const float expected[] = {item.expected.r, item.expected.g, item.expected.b,
                                  item.expected.a};
        for (uint32 component = 0; component < 4; ++component) {
            const float difference = f.Value(0, 0, component) - expected[component];
            CHECK(difference > -1.0e-6f && difference < 1.0e-6f);
        }
    }
}

// 공유 샘플러는 텍스처 자신의 샘플러를 쓰지 않는다(Point·Clamp 텍스처를 SharedWrap으로 읽는다).
TEST(BakeMaterialTexture_EvaluateSharedSampler) {
    EvalFixture f;
    BakeTexture texture(f.allocator);
    texture.sampler.filter = BakeTextureFilter::Point;
    texture.sampler.addressU = TextureAddress::Clamp;
    BakeTextureMip mip;
    mip.sizeX = 2;
    mip.sizeY = 1;
    REQUIRE(texture.mips.TryPushBack(mip).IsOk());
    REQUIRE(texture.texels.TryPushBack(LinearColor(1.0f, 0.0f, 0.0f, 1.0f)).IsOk());
    REQUIRE(texture.texels.TryPushBack(LinearColor(3.0f, 0.0f, 0.0f, 1.0f)).IsOk());
    const BakeTexture* textures[] = {&texture, &texture};
    f.inputs.textures = textures;
    const float components[] = {0.0f, 0.5f};
    const IrValueId uv = f.Take(f.builder.FloatConstant(components));
    IrTextureSampleDesc shared = Desc(IrTextureMipMode::Level);
    shared.samplerSource = IrSamplerSource::SharedWrap;
    const IrValueId outputs[] = {
        Sample(f, Desc(IrTextureMipMode::Level), Slot(f, 1), uv, f.Float(0.0f)),
        Sample(f, shared, Slot(f, 1), uv, f.Float(0.0f))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.module.Textures().Size() == 2);
    REQUIRE(f.Run(1).IsOk());
    CHECK(f.Value(0, 0) == 1.0f);
    CHECK(f.Value(1, 0) == 2.0f);
}

// 공급 계약: 텍스처가 없거나, mip이 없거나, 종류가 다르면 InvalidArgument다.
TEST(BakeMaterialTexture_EvaluateRejectsSupply) {
    SystemAllocator allocator;
    BakeTexture empty(allocator);
    BakeTexture wrongKind(allocator);
    REQUIRE(MakeChain(wrongKind, LinearColor(1.0f, 1.0f, 1.0f, 1.0f)));
    wrongKind.kind = IrTextureKind::Texture2DArray;
    const BakeTexture* const supplies[] = {nullptr, &empty, &wrongKind};
    for (const BakeTexture* const& supply : supplies) {
        EvalFixture f;
        f.inputs.textures = Span<const BakeTexture* const>(&supply, 1);
        const IrValueId outputs[] = {
            Sample(f, Desc(IrTextureMipMode::Level), Slot(f, 1), ConstantUv(f), f.Float(0.0f))};
        REQUIRE(f.Build(outputs));
        const Result<void> run = f.Run(1);
        CHECK(!run && run.Error() == ErrorCode::InvalidArgument);
    }
}

// 정점 단계(CustomizedUv0): gather와 Level은 값이 나오고, 미분 표본은 거부한다(번역기는 정점 단계에
// 만들지 않는다).
TEST(BakeMaterialTexture_EvaluateVertexStage) {
    const struct {
        IrTextureMipMode mode;
        IrTextureGather gather;
        bool accepted;
    } cases[] = {{IrTextureMipMode::Level, IrTextureGather::None, true},
                 {IrTextureMipMode::Implicit, IrTextureGather::Red, true},
                 {IrTextureMipMode::Implicit, IrTextureGather::None, false},
                 {IrTextureMipMode::Bias, IrTextureGather::None, false}};
    for (const auto& item : cases) {
        EvalFixture f;
        BakeTexture texture(f.allocator);
        REQUIRE(MakeChain(texture, LinearColor(5.0f, 5.0f, 5.0f, 5.0f)));
        const BakeTexture* textures[] = {&texture};
        f.inputs.textures = textures;
        uint32 corners[CornerSlots * 2] = {};
        f.inputs.Set("TexCoord", corners, 2, 1, true);
        const bool operand =
            item.mode == IrTextureMipMode::Bias || item.mode == IrTextureMipMode::Level;
        const IrValueId uv = f.TexCoord(f.UInt(0));
        constexpr uint8 Plane[] = {0, 1};
        f.Extra(IrEntry::Vertex, "CustomizedUv0",
                f.Swizzle(Sample(f, Desc(item.mode, item.gather), Slot(f, 1), uv,
                                 operand ? f.Float(0.0f) : NoIrValue),
                          Plane));
        const IrValueId outputs[] = {uv};
        const bool built = f.Build(outputs);
        if (item.accepted) {
            REQUIRE(built);
            REQUIRE(f.Run(BakeMaterialLanes).IsOk());
            CHECK(f.Value(0, 0) == 5.0f && f.Value(0, BakeMaterialLanes - 1, 1) == 5.0f);
        } else if (built) {
            const Result<void> run = f.Run(BakeMaterialLanes);
            CHECK(!run && run.Error() == ErrorCode::InvalidArgument);
        }
    }
}

} // namespace bake_material_texture_tests_file
