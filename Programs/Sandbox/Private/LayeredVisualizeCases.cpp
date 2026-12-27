#include "LayeredVisualizeCases.h"

#include "ForwardLightingReference.h"
#include <Core/Assert.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Shared/LayeredVisualizeLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render;

namespace layered_visualize_cases {

constexpr uint32 OcclusionCode = 204;
constexpr uint32 TopRoughnessCode = 102;
// 10 bit float(지수 5, 가수 5)의 1, 1/2, 1/4, 1/8이다.
constexpr uint32 Float10One = 15u << 5;
constexpr uint32 Float10Half = 14u << 5;
constexpr uint32 Float10Quarter = 13u << 5;
constexpr uint32 Float10Eighth = 12u << 5;
constexpr uint32 PlainState = LayeredStateGreyWeight | LayeredStateTopLayer;

constexpr double Unorm(uint32 code, uint32 bits) noexcept {
    return static_cast<double>(code) / ((1u << bits) - 1u);
}

constexpr double Square(double value) noexcept {
    return value * value;
}

Vec3d Multiply(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

// 저장하는 부호와 그 값이다.
struct StoredColor {
    uint32 code = 0;
    Vec3d value;
};

// 감마 2 색 20 bit(7:7:6)다.
constexpr StoredColor Color776(uint32 r, uint32 g, uint32 b) noexcept {
    return StoredColor{r | g << 7 | b << 14,
                       Vec3d(Square(Unorm(r, 7)), Square(Unorm(g, 7)), Square(Unorm(b, 6)))};
}

// 감마 2 색 24 bit와 선형 값 8 bit다.
StoredColor ColorAndValue(uint32 r, uint32 g, uint32 b, uint32 value) noexcept {
    return StoredColor{r | g << 8 | b << 16 | value << 24,
                       Vec3d(Square(Unorm(r, 8)), Square(Unorm(g, 8)), Square(Unorm(b, 8)))};
}

uint32 Octahedral(const Vec3d& normal, uint32 bits) noexcept {
    const Vec2d code = ReferenceOctahedralCode(normal);
    const double largest = static_cast<double>((1u << bits) - 1u);
    return static_cast<uint32>(code.x * largest + 0.5) | static_cast<uint32>(code.y * largest + 0.5)
                                                             << bits;
}

constexpr Vec3d NormalFront(0.8, 0.6, 0.0);
constexpr Vec3d NormalSide(1.0 / 3.0, -2.0 / 3.0, 2.0 / 3.0);
constexpr Vec3d NormalBack(-6.0 / 7.0, 2.0 / 7.0, 3.0 / 7.0);

StoredColor DiffuseOf(uint32 closure) noexcept {
    return Color776(90 - closure * 10, 40 + closure * 6, 20 + closure * 5);
}

constexpr StoredColor F0 = Color776(25, 30, 12);

// 단어를 차례로 넣고, 넣은 값이 보여야 하는 줄을 적는다.
class CaseWriter {
public:
    CaseWriter(LayeredVisualizeCase& drawn, uint32 kind, const char* name) noexcept
        : drawn_(drawn) {
        drawn.kind = kind;
        drawn.name = name;
        drawn.closures = 1;
        drawn.occlusion = Unorm(OcclusionCode, 8);
        drawn.topRoughness = Unorm(TopRoughnessCode, 8);
        drawn.topNormal = NormalFront;
        drawn.topLayer = LayeredTopSurface | TopRoughnessCode << LayeredTopRoughnessShift |
                         Octahedral(NormalFront, LayeredTopNormalBits) << LayeredTopNormalShift;
        for (Vec3d& normal : drawn.normals) {
            normal = NormalFront;
        }

        // 단일 전용 배치는 최상층 데이터의 거칠기를 쓴다.
        drawn.roughness[0] = drawn.topRoughness;
    }

    void Header(uint32 layout, uint32 fields) noexcept {
        Add(layout | OcclusionCode << LayeredOcclusionShift | fields);
    }

    void Add(uint32 word) noexcept {
        ROCKS_ASSERT(drawn_.wordCount < LayeredVisualizeCase::MaxWords);
        drawn_.words[drawn_.wordCount++] = word;
    }

    void Text(uint32 row, const char* text) noexcept {
        LayeredVisualizeRow line;
        line.text = text;
        AddRow(row, line);
    }

    void Numbers(uint32 row, uint32 count, const Vec3d& values, double slack = 0.0) noexcept {
        LayeredVisualizeRow line;
        line.count = count;
        line.values = values;
        line.slack = slack;
        AddRow(row, line);
    }

    // 확산색과 F0의 하위 12 bit다.
    void Colors(const StoredColor& diffuse) noexcept {
        Add(diffuse.code | (F0.code & 0xFFFu) << 20);
        drawn_.colors[closure_] = diffuse.value + F0.value;
        Numbers(LayeredVisualizeRowDiffuse, 3, diffuse.value);
        Numbers(LayeredVisualizeRowF0, 3, F0.value);
    }

    // slab의 두 단어다.
    void Core(uint32 roughness, uint32 anisotropy = 128, uint32 phase = 128) noexcept {
        Colors(DiffuseOf(closure_));
        Add(F0.code >> 12 | roughness << 8 | anisotropy << 16 | phase << 24);
        Roughness(Unorm(roughness, 8));
    }

    void Roughness(double value) noexcept {
        drawn_.roughness[closure_] = value;
        Numbers(LayeredVisualizeRowRoughness, 1, Vec3d(value, 0.0, 0.0));
    }

    void Weight(const Vec3d& weight) noexcept {
        drawn_.colors[closure_] = Multiply(drawn_.colors[closure_], weight);
        Numbers(LayeredVisualizeRowWeight, 3, weight);
    }

    void Normal(const Vec3d& normal) noexcept {
        drawn_.normals[closure_] = normal;
    }

    void NextClosure() noexcept {
        ++closure_;
    }

    // 단어 수에서 읽는 byte를 정한다. 최상층 데이터는 늘 읽는다.
    void Finish(uint32 closures, bool scatters) noexcept {
        drawn_.closures = closures;
        drawn_.bytes = (drawn_.wordCount + 1u + (scatters ? LayeredScatterWords : 0u)) * 4u;
    }

private:
    void AddRow(uint32 row, LayeredVisualizeRow line) noexcept {
        // 표에는 closure 넷까지 보인다.
        if (closure_ < 4) {
            ROCKS_ASSERT(drawn_.rowCount < LayeredVisualizeCase::MaxRows);
            line.closure = closure_;
            line.row = row;
            drawn_.rows[drawn_.rowCount++] = line;
        }
    }

    LayeredVisualizeCase& drawn_;
    uint32 closure_ = 0;
};

uint32 F0High() noexcept {
    return F0.code >> 12 << 24;
}

void MakeSimple(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindSimple, "Simple");
    writer.Header(LayeredKindSimple, 153u << 16 | F0High());
    writer.Colors(DiffuseOf(0));
    writer.Roughness(0.6);
    writer.Text(LayeredVisualizeRowF90, "-");
    writer.Text(LayeredVisualizeRowModelValues, "-");
    writer.Finish(1, false);
}

// F90, fuzz, 얇은 표면이 있는 단일 slab이다.
void MakeSingle(LayeredVisualizeCase& drawn) noexcept {
    constexpr uint32 State = PlainState | LayeredStateF90 | LayeredStateFuzz | LayeredStateThin;
    CaseWriter writer(drawn, LayeredKindSingle, "Single slab");
    writer.Header(LayeredKindSingle, State << LayeredSingleStateShift);
    writer.Core(51);
    // 색차 Co = 64 / 255, Cg = 0이다.
    writer.Add(192u | 128u << 8);
    const StoredColor fuzz = Color776(127, 64, 21);
    writer.Add(fuzz.code | 32u << 20 | 47u << 26);
    writer.Numbers(LayeredVisualizeRowF90, 3,
                   Vec3d(1.0, 1.0 - Unorm(64, 8), 1.0 - 2.0 * Unorm(64, 8)));
    writer.Numbers(LayeredVisualizeRowFuzzColor, 3, fuzz.value);
    writer.Numbers(LayeredVisualizeRowFuzz, 2, Vec3d(Unorm(32, 6), Unorm(47, 6), 0.0));
    writer.Text(LayeredVisualizeRowThin, "Yes");
    writer.Text(LayeredVisualizeRowScattering, "None");
    writer.Text(LayeredVisualizeRowHaze, "-");
    writer.Finish(1, false);
}

// 무게가 색인 closure와 산란하는 closure가 섞인 세 층이다.
void MakeComplex(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindComplex, "Complex");
    writer.Header(LayeredKindComplex | LayeredFlagSubsurface,
                  3u << LayeredClosureCountShift | 2u << LayeredBasisCountShift);
    writer.Add(Octahedral(NormalSide, 16));
    writer.Add(Octahedral(NormalBack, 16));
    drawn.bases = 2;

    writer.Add(PlainState | Float10Half << LayeredStateWeightShift);
    writer.Core(26);
    writer.Weight(Vec3d(0.5, 0.5, 0.5));
    writer.Normal(NormalSide);
    writer.Text(LayeredVisualizeRowTransmittanceAbove, "-");

    writer.NextClosure();
    writer.Add(1u << LayeredStateBasisShift | LayeredStateTransmittanceAbove);
    // RG11B10 (1, 1/2, 1/4)다.
    writer.Add(15u << 6 | (14u << 6) << 11 | Float10Quarter << 22);
    writer.Core(128);
    writer.Weight(Vec3d(1.0, 0.5, 0.25));
    writer.Normal(NormalBack);
    const StoredColor above = ColorAndValue(255, 128, 64, 153);
    writer.Add(above.code);
    writer.Numbers(LayeredVisualizeRowTransmittanceAbove, 3, above.value);
    writer.Numbers(LayeredVisualizeRowCoverageAbove, 1, Vec3d(0.6, 0.0, 0.0));

    writer.NextClosure();
    writer.Add(LayeredStateGreyWeight | LayeredStateMeanFreePath |
               LayeredScatterDiffusion << LayeredStateScatterShift |
               Float10Quarter << LayeredStateWeightShift);
    writer.Core(255, 128, 191);
    writer.Weight(Vec3d(0.25, 0.25, 0.25));
    writer.Normal(NormalSide);
    // 평균 자유 경로 (2, 24, 0.5) cm다.
    writer.Add(16u << 6 | (19u << 6 | 32u) << 11 | Float10Half << 22);
    writer.Text(LayeredVisualizeRowScattering, "Diffusion");
    writer.Numbers(LayeredVisualizeRowMeanFreePath, 3, Vec3d(2.0, 24.0, 0.5));
    writer.Numbers(LayeredVisualizeRowPhase, 1, Vec3d(Unorm(191, 8) * 2.0 - 1.0, 0.0, 0.0));
    writer.Finish(3, true);
}

void MakeWater(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindWater, "Water");
    const StoredColor base = Color776(20, 60, 50);
    writer.Header(LayeredKindWater, 38u << 17 | base.code >> 12 << 24);
    writer.Add(64u | 32u << 7 | 21u << 14 | (base.code & 0xFFFu) << 20);
    drawn.colors[0] = base.value;
    writer.Numbers(LayeredVisualizeRowDiffuse, 3, base.value);
    writer.Numbers(LayeredVisualizeRowRoughness, 1, Vec3d(Unorm(38, 7), 0.0, 0.0));
    writer.Numbers(LayeredVisualizeRowModelValues, 3,
                   Vec3d(Unorm(32, 7), Unorm(21, 6), Unorm(64, 7)));
    writer.Finish(1, false);
}

void MakeHair(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindHair, "Hair");
    const StoredColor base = ColorAndValue(200, 150, 100, 77);
    writer.Header(LayeredKindHair, 0);
    writer.Add(base.code);
    writer.Add(51u | 128u << 8 | 204u << 16);
    drawn.colors[0] = base.value;
    writer.Numbers(LayeredVisualizeRowDiffuse, 3, base.value);
    writer.Numbers(LayeredVisualizeRowRoughness, 1, Vec3d(Unorm(77, 8), 0.0, 0.0));
    writer.Text(LayeredVisualizeRowF0, "-");
    writer.Text(LayeredVisualizeRowThin, "-");
    writer.Numbers(LayeredVisualizeRowModelValues, 3, Vec3d(0.2, Unorm(128, 8), 0.8));
    writer.Finish(1, false);
}

void MakeEye(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindEye, "Eye");
    const StoredColor base = ColorAndValue(100, 150, 200, 26);
    writer.Header(LayeredKindEye, 230u << 16 | 77u << 24);
    writer.Add(base.code);
    writer.Add(Octahedral(NormalFront, 8) | Octahedral(NormalSide, 8) << 16);
    drawn.colors[0] = base.value;
    writer.Numbers(LayeredVisualizeRowDiffuse, 3, base.value);
    writer.Numbers(LayeredVisualizeRowModelValues, 3, Vec3d(Unorm(230, 8), Unorm(77, 8), 0.0));
    writer.Finish(1, true);
}

void MakeToon(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindToon, "Toon");
    const StoredColor base = ColorAndValue(250, 120, 60, 13);
    writer.Header(LayeredKindToon, 179u << 16 | 64u << 24);
    writer.Add(base.code);
    writer.Add(0);
    drawn.colors[0] = base.value;
    writer.Numbers(LayeredVisualizeRowDiffuse, 3, base.value);
    writer.Numbers(LayeredVisualizeRowRoughness, 1, Vec3d(Unorm(179, 8), 0.0, 0.0));
    writer.Numbers(LayeredVisualizeRowModelValues, 3, Vec3d(Unorm(13, 8), Unorm(64, 8), 0.0));
    writer.Finish(1, false);
}

// 이방성, 흐린 광택, 글린트, specular profile이 함께 있는 특수 복합이다.
void MakeSpecial(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredVisualizeKindSpecial, "Special complex");
    writer.Header(LayeredKindComplex, 1u << LayeredClosureCountShift |
                                          1u << LayeredBasisCountShift |
                                          LayeredBasisTangent << LayeredBasisTypesShift |
                                          LayeredComplexPathSpecialSlab << LayeredComplexPathShift);
    writer.Add(Octahedral(NormalSide, LayeredTopNormalBits));
    drawn.bases = 1;
    writer.Add(PlainState | LayeredStateAnisotropy | LayeredStateHaze | LayeredStateGlint |
               LayeredStateSpecularProfile | Float10One << LayeredStateWeightShift);
    writer.Core(77, 191);
    writer.Weight(Vec3d(1.0, 1.0, 1.0));
    writer.Normal(NormalSide);
    writer.Add(204u | 32u << 8 | 128u << 16 | 128u << 24);
    // 비율 0x4000 / 65535의 하위와 상위 byte가 UV 단어 둘의 위에 있다.
    writer.Add(0x123456u);
    writer.Add(0x654321u | 0x40u << 24);
    writer.Add(0);
    writer.Add(0);
    writer.Add(7);
    writer.Numbers(LayeredVisualizeRowAnisotropy, 1, Vec3d(Unorm(191, 8) * 2.0 - 1.0, 0.0, 0.0));
    writer.Numbers(LayeredVisualizeRowHaze, 2, Vec3d(Unorm(32, 7), 0.8, 0.0));
    writer.Numbers(LayeredVisualizeRowGlintDensity, 1, Vec3d(0.25, 0.0, 0.0));
    writer.Numbers(LayeredVisualizeRowSpecularProfile, 1, Vec3d(7.0, 0.0, 0.0));
    writer.Text(LayeredVisualizeRowThin, "No");
    writer.Text(LayeredVisualizeRowFuzzColor, "-");
    writer.Finish(1, false);
}

// 단일 slab의 전용 배치다.
void MakeDedicated(LayeredVisualizeCase& drawn, uint32 dedicated) noexcept {
    constexpr const char* Names[] = {"",     "Clear coat", "Cloth",
                                     "Wrap", "Profile",    "Two-sided wrap"};
    const bool scatters = dedicated >= LayeredDedicatedWrap;
    CaseWriter writer(drawn, LayeredVisualizeKindDedicated + dedicated, Names[dedicated]);
    writer.Header(LayeredKindSingle | (scatters ? LayeredFlagSubsurface : 0u),
                  dedicated << LayeredDedicatedShift | F0High());
    writer.Colors(DiffuseOf(0));
    const Vec3d top(drawn.topRoughness, 0.0, 0.0);
    if (dedicated == LayeredDedicatedClearCoat) {
        // 단어의 거칠기가 아래층의 것이다.
        writer.Add(204u | 127u << 8 | 0x8000u | 128u << 16 | 128u << 24);
        writer.Roughness(0.8);
        writer.Numbers(LayeredVisualizeRowHaze, 2, Vec3d(1.0, drawn.topRoughness, 0.0));
    } else if (dedicated == LayeredDedicatedCloth) {
        writer.Add(255u | 51u << 8 | 0u << 16 | 153u << 24);
        writer.Numbers(LayeredVisualizeRowRoughness, 1, top);
        writer.Numbers(LayeredVisualizeRowFuzzColor, 3, Vec3d(1.0, 0.2, 0.0));
        writer.Numbers(LayeredVisualizeRowFuzz, 2, Vec3d(0.6, drawn.topRoughness, 0.0));
    } else if (dedicated == LayeredDedicatedProfile) {
        writer.Add(3u | 153u << 8 | (51u | 32u << 8) << 16);
        writer.Text(LayeredVisualizeRowScattering, "Profile");
        writer.Text(LayeredVisualizeRowMeanFreePath, "-");
        writer.Numbers(LayeredVisualizeRowScatterProfile, 2, Vec3d(3.0, 0.6, 0.0));
        writer.Numbers(LayeredVisualizeRowHaze, 2, Vec3d(Unorm(32, 7), 0.2, 0.0));
    } else {
        writer.Add(Float10One << 20 | Float10Half << 10 | Float10Quarter);
        writer.Text(LayeredVisualizeRowScattering, Names[dedicated]);
        writer.Numbers(LayeredVisualizeRowMeanFreePath, 3, Vec3d(1.0, 0.5, 0.25));
        // 불투명도 부호가 0이라 위상 이방성이 1이다.
        writer.Numbers(LayeredVisualizeRowPhase, 1, Vec3d(1.0, 0.0, 0.0));
    }

    writer.Finish(1, scatters);
}

// 겉층의 거친 굴절이 있는 두 층이다. 산란 표지가 없어도 산란 데이터를 읽는다.
void MakeRoughRefraction(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredVisualizeKindRoughRefraction, "Rough refraction");
    writer.Header(LayeredKindComplex, 2u << LayeredClosureCountShift |
                                          1u << LayeredBasisCountShift |
                                          LayeredHeaderRoughRefraction);
    writer.Add(Octahedral(NormalFront, 16));
    drawn.bases = 1;
    writer.Add(PlainState | Float10Half << LayeredStateWeightShift);
    writer.Core(51);
    writer.Weight(Vec3d(0.5, 0.5, 0.5));
    writer.NextClosure();
    writer.Add(LayeredStateGreyWeight | Float10Quarter << LayeredStateWeightShift);
    writer.Core(102);
    writer.Weight(Vec3d(0.25, 0.25, 0.25));
    writer.Finish(2, true);
}

void MakeEightClosures(LayeredVisualizeCase& drawn) noexcept {
    CaseWriter writer(drawn, LayeredKindComplex, "Complex");
    writer.Header(LayeredKindComplex,
                  LayeredMaxClosures << LayeredClosureCountShift | 1u << LayeredBasisCountShift);
    writer.Add(Octahedral(NormalFront, 16));
    drawn.bases = 1;
    for (uint32 closure = 0; closure < LayeredMaxClosures; ++closure) {
        writer.Add(LayeredStateGreyWeight | Float10Eighth << LayeredStateWeightShift);
        writer.Core(20 + closure * 30);
        writer.Weight(Vec3d(0.125, 0.125, 0.125));
        writer.NextClosure();
    }

    writer.Finish(LayeredMaxClosures, false);
}

Vec3d Widen(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

uint32 PackBytes(const uint8 (&bytes)[4]) noexcept {
    return uint32{bytes[0]} | uint32{bytes[1]} << 8 | uint32{bytes[2]} << 16 |
           uint32{bytes[3]} << 24;
}

} // namespace layered_visualize_cases

LayeredVisualizeCase MakeLayeredVisualizeCase(uint32 index) noexcept {
    using namespace layered_visualize_cases;
    LayeredVisualizeCase drawn;
    switch (index) {
    case LayeredKindNone:
        break;
    case LayeredKindSimple:
        MakeSimple(drawn);
        break;
    case LayeredKindSingle:
        MakeSingle(drawn);
        break;
    case LayeredKindComplex:
        MakeComplex(drawn);
        break;
    case LayeredKindWater:
        MakeWater(drawn);
        break;
    case LayeredKindHair:
        MakeHair(drawn);
        break;
    case LayeredKindEye:
        MakeEye(drawn);
        break;
    case LayeredKindToon:
        MakeToon(drawn);
        break;
    case LayeredVisualizeKindSpecial:
        MakeSpecial(drawn);
        break;
    case LayeredVisualizeKindRoughRefraction:
        MakeRoughRefraction(drawn);
        break;
    case LayeredVisualizeCaseCount - 1:
        MakeEightClosures(drawn);
        break;
    default:
        MakeDedicated(drawn, index - LayeredVisualizeKindDedicated);
        break;
    }

    return drawn;
}

LayeredVisualizeCase MakeGBufferVisualizeCase(uint32 index) noexcept {
    using namespace layered_visualize_cases;
    // GPU는 sRGB 텍셀을 풀 때 8 bit 값의 반 단계까지 어긋날 수 있다. 0.7 근처에서 이만큼이다.
    constexpr double DecodedColorSlack = 0.004;
    constexpr ShadingModel Models[] = {ShadingModel::Unlit, ShadingModel::DefaultLit,
                                       ShadingModel::Hair, ShadingModel::Cloth};
    const ShadingModel model = Models[index % 4];
    const GBufferShaderSettings settings{};
    GBufferSurface surface;
    surface.normal = Vec3(0.8f, index < 4 ? 0.6f : -0.6f, 0.0f);
    surface.baseColor = Vec3(0.7f, 0.4f, 0.1f + 0.05f * static_cast<float>(index));
    surface.metallic = 0.25f;
    surface.specular = 0.5f;
    surface.roughness = 0.4f;
    surface.ambientOcclusion = 0.8f;
    surface.shadingModel = static_cast<uint32>(model);
    if (model == ShadingModel::Cloth) {
        surface.subsurfaceColor = Vec3(0.9f, 0.3f, 0.2f);
        surface.customData0 = 0.6f;
    }

    const GBufferTexels texels = EncodeGBuffer(surface, settings);
    LayeredVisualizeCase drawn;
    drawn.gbuffer[0] = texels.a;
    drawn.gbuffer[1] = PackBytes(texels.b);
    drawn.gbuffer[2] = PackBytes(texels.c);
    drawn.gbuffer[3] = PackBytes(texels.d);
    if (model == ShadingModel::Unlit) {
        return drawn;
    }

    const GBufferSurface stored = DecodeGBuffer(texels, settings);
    CaseWriter writer(drawn, LayeredVisualizeKindGBuffer, "GBuffer");
    const Vec3d base = Widen(stored.baseColor);
    const double metallic = stored.metallic;
    const double dielectric = 0.08 * stored.specular;
    Vec3d diffuse = base;
    Vec3d f0;
    if (model != ShadingModel::Hair) {
        diffuse = base * (1.0 - metallic);
        f0 = base * metallic + Vec3d(dielectric, dielectric, dielectric) * (1.0 - metallic);
        f0 = f0 * (model == ShadingModel::Cloth ? 1.0 - stored.customData0 : 1.0);
        writer.Numbers(LayeredVisualizeRowF0, 3, f0, DecodedColorSlack);
    }

    if (model == ShadingModel::Cloth) {
        writer.Numbers(LayeredVisualizeRowFuzzColor, 3, Widen(stored.subsurfaceColor));
    }

    writer.Numbers(LayeredVisualizeRowDiffuse, 3, diffuse, DecodedColorSlack);
    writer.Numbers(LayeredVisualizeRowModelValues, 3,
                   Vec3d(metallic, stored.specular, static_cast<double>(model)));
    drawn.bytes = 16;
    drawn.occlusion = stored.ambientOcclusion;
    drawn.topRoughness = stored.roughness;
    drawn.topNormal = Widen(stored.normal);
    drawn.normals[0] = drawn.topNormal;
    drawn.colors[0] = diffuse + f0;
    return drawn;
}

} // namespace sandbox
