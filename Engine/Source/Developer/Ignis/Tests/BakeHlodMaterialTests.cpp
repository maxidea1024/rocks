// HLOD 용도의 머티리얼 평가 시험이다(Docs/Design/Ignis 14.9.12절 — CPU 단독): 문맥 값 규칙, 공급의
// 카메라와 인스턴스 값, 고정된 전환, 결과 찾기, 인스턴스 사이의 공유, 결과 읽기.
#include "../Private/Material/BakeHlodProgram.h"
#include "../Private/Material/BakeHlodSupply.h"
#include "../Private/Material/BakeHlodSurfaceReader.h"
#include "../Private/Material/BakeMaterialScan.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

using namespace rocks;
namespace bake_hlod_material_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

constexpr double ViewDistance = 750.0;
constexpr float Tolerance = 1.0e-6f;

bool Near(const Vec3& value, const Vec3d& expected) noexcept {
    return math::Abs(value.x - expected.x) <= Tolerance &&
           math::Abs(value.y - expected.y) <= Tolerance &&
           math::Abs(value.z - expected.z) <= Tolerance;
}

// 공급 시험의 틀이다. 모든 칸은 첫 삼각형의 (¼, ¼)이고, 홀수 quad는 뒷면이다.
struct HlodSupplyFixture : SupplyFixture {
    HlodSupplyFixture() noexcept {
        CHECK(table.BuildHlod(BakeHlodTargetFacts{}).IsOk());
        for (uint32 quad = 0; quad < BakeMaterialQuads; ++quad) {
            for (uint32 texel = 0; texel < BakeMaterialQuadTexels; ++texel) {
                points[BakeMaterialQuadLane(quad, texel)].isFront = quad % 2 == 0;
            }
        }
    }

    // 지금 메시와 인스턴스로 name을 채운다.
    Result<void> Read(StringView name, bool isTwoSided = false, bool narrow = false) noexcept {
        BakeHlodProgram program;
        program.table = &table;
        program.isTwoSided = isTwoSided;
        source.surface = instance;
        BakeHlodSupply supply(program, values, mesh, source, view, ViewDistance);
        CHECK(supply.SetPoints(points).IsOk());
        BakeMaterialBatch batch;
        batch.kind = BakeMaterialBatchKind::PointQuad;
        batch.barycentrics = barycentrics;
        return Call(supply, name, batch, narrow);
    }

    Vec3 Vector(uint32 lane) const noexcept {
        return Vec3(Value(lane, 0), Value(lane, 1), Value(lane, 2));
    }

    BakeSupplyPoint points[BakeMaterialLanes];
    BakeHlodInstance source;
};

constexpr uint32 BackLane = BakeMaterialQuadLanes;

// 진입점 결과를 손으로 만든 모듈과 그 프로그램이다.
struct HlodProgramFixture : EvalFixture {
    HlodProgramFixture() noexcept {
        CHECK(table.BuildHlod(facts).IsOk());
        traits.blendMode = BlendMode::Masked;
    }

    void Surface(StringView slot, IrValueId value) noexcept {
        Extra(IrEntry::Surface, slot, value);
    }

    IrValueId Color(float x, float y, float z) noexcept {
        const float components[] = {x, y, z};
        return Take(builder.FloatConstant(components));
    }

    IrValueId Switch(StringView condition, IrValueId whenTrue, IrValueId whenFalse) noexcept {
        return Take(builder.Select(Input(condition, IrBool(1), IrFrequency::Constant), whenTrue,
                                   whenFalse));
    }

    // 모듈을 만들고 훑어 프로그램을 잇는다.
    Result<void> Link() noexcept {
        if (!BuildModule(Span<const IrValueId>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        program.module = &module;
        program.table = &table;
        program.scan = &scan;
        if (auto scanned = ScanBakeMaterial(module, traits, table, scan); !scanned) {
            return scanned;
        }

        return LinkBakeHlodProgram(program, traits);
    }

    // 상수뿐인 머티리얼의 첫 칸을 읽는다.
    BakeHlodSurface Read(bool isFront = true) noexcept {
        IrValueId list[BakeHlodRoots::Count];
        const uint32 count = program.roots.List(list);
        CHECK(evaluator.Prepare(module, Span<const IrValueId>(list, count), table, program.options)
                  .IsOk());
        CHECK(Run(BakeMaterialLanes, BakeMaterialBatchKind::PointQuad).IsOk());
        return BakeHlodSurfaceReader(program, evaluator).Read(0, isFront);
    }

    BakeHlodTargetFacts facts;
    MaterialTraitsDesc traits;
    BakeMaterialScan scan{allocator};
    BakeHlodProgram program;
};

} // namespace

// 표면 규칙과 다른 값만 바뀌고, 번역 대상의 값은 상수로 굳는다.
TEST(BakeHlodMaterial_Rules) {
    SystemAllocator allocator;
    BakeContextTable table(allocator);
    const auto general = table.Build(BakeMaterialUse::Hlod);
    CHECK(!general && general.Error() == ErrorCode::InvalidArgument);
    for (const bool isDeferred : {false, true}) {
        BakeHlodTargetFacts facts;
        facts.isDeferred = isDeferred;
        facts.capabilityTier =
            isDeferred ? shader::ShaderCapabilityTier::Sm6 : shader::ShaderCapabilityTier::Sm5;
        REQUIRE(table.BuildHlod(facts).IsOk());
        CHECK(table.Use() == BakeMaterialUse::Hlod);
        const auto constantOf = [&table](StringView name) noexcept {
            const BakeContextRule& rule = table.Rule(ContextIndex(name));
            CHECK(rule.source == BakeContextSource::Constant);
            return rule.constant[0];
        };
        CHECK(constantOf("RenderPathDeferred") == (isDeferred ? 1.0f : 0.0f));
        CHECK(constantOf("RenderPathForwardPlus") == (isDeferred ? 0.0f : 1.0f));
        CHECK(constantOf("CapabilityTierSm6") == (isDeferred ? 1.0f : 0.0f));
        CHECK(constantOf("CapabilityTierSm5") == (isDeferred ? 0.0f : 1.0f));
        CHECK(constantOf("LightBakePass") == 0.0f);
        CHECK(constantOf("IsOrthographic") == 0.0f);
    }

    // 표면 규칙과 다른 값은 이것뿐이다.
    BakeContextTable surface(allocator);
    REQUIRE(surface.Build(BakeMaterialUse::Surface).IsOk());
    const StringView changed[] = {"RenderPathDeferred", "RenderPathForwardPlus",
                                  "CapabilityTierSm5",  "CapabilityTierSm6",
                                  "LightBakePass",      "IsOrthographic",
                                  "CameraVector",       "CameraPosition",
                                  "WorldViewOrigin",    "PixelDepth",
                                  "TwoSidedSign",       "ReflectionVector",
                                  "PixelNormal",        "PerInstanceCustomData",
                                  "PerInstanceRandom",  "PerInstanceCustomData3Vector"};
    REQUIRE(table.Size() == surface.Size());
    for (usize index = 0; index < table.Size(); ++index) {
        bool isChanged = false;
        for (const StringView name : changed) {
            isChanged = isChanged || MaterialContextValues()[index].name == name;
        }

        const BakeContextRule& rule = table.Rule(index);
        const BakeContextRule& base = surface.Rule(index);
        CHECK(isChanged || (rule.status == base.status && rule.source == base.source &&
                            rule.field == base.field && rule.perLane == base.perLane &&
                            rule.dependsOnTransform == base.dependsOnTransform));
    }

    const StringView dependent[] = {"CameraVector",     "CameraPosition", "WorldViewOrigin",
                                    "ReflectionVector", "PixelNormal",    "PerInstanceCustomData",
                                    "PerInstanceRandom"};
    for (const StringView name : dependent) {
        const BakeContextRule& rule = table.Rule(ContextIndex(name));
        CHECK(rule.status == BakeMaterialStatus::Exact && rule.dependsOnTransform);
    }

    const StringView shared[] = {"PixelDepth", "TwoSidedSign", "VertexColor", "TexCoord"};
    for (const StringView name : shared) {
        CHECK(!table.Rule(ContextIndex(name)).dependsOnTransform);
    }
}

// 카메라는 보이는 쪽 정점 법선 위의 가시 거리에 있다.
TEST(BakeHlodMaterial_SupplyCamera) {
    HlodSupplyFixture f;
    // 법선은 ¾(0, 0, 1) + ¼(0, 1, 0)을 정규화한 것이다(v2의 법선 (1, 0, 0)은 world로 (0, 1, 0)).
    const Vec3d normal = Vec3d(0.0, 0.25, 0.75).NormalizedOr(Vec3d::Zero());
    REQUIRE(f.Read("CameraVector").IsOk());
    CHECK(Near(f.Vector(0), normal));
    // 한쪽 면 머티리얼은 뒷면도 정점 법선 쪽에서 본다.
    CHECK(Near(f.Vector(BackLane), normal));
    REQUIRE(f.Read("CameraVector", true).IsOk());
    CHECK(Near(f.Vector(0), normal));
    CHECK(Near(f.Vector(BackLane), -normal));
    REQUIRE(f.Read("TwoSidedSign", true).IsOk());
    CHECK(f.Value(0) == 1.0f && f.Value(BackLane) == -1.0f);
    REQUIRE(f.Read("TwoSidedSign").IsOk());
    CHECK(f.Value(0) == 1.0f && f.Value(BackLane) == 1.0f);
    REQUIRE(f.Read("PixelDepth", false, true).IsOk());
    CHECK(f.Value(0) == static_cast<float>(ViewDistance));

    // 점은 지역 (5, 2.5, 0)이다.
    const Vec3d world = f.instance.localToWorld.TransformPoint(Vec3d(5.0, 2.5, 0.0));
    const StringView positions[] = {"CameraPosition", "WorldViewOrigin"};
    for (const StringView name : positions) {
        REQUIRE(f.Read(name).IsOk());
        const Vec3d expected = world + normal * ViewDistance;
        constexpr double PositionTolerance = 1.0e-3;
        CHECK(math::Abs(f.DoubleValue(0, 0) - expected.x) <= PositionTolerance);
        CHECK(math::Abs(f.DoubleValue(0, 1) - expected.y) <= PositionTolerance);
        CHECK(math::Abs(f.DoubleValue(0, 2) - expected.z) <= PositionTolerance);
    }

    // 칸마다 다른 값은 좁은 칸에 쓰지 않는다.
    const auto narrow = f.Read("CameraVector", false, true);
    CHECK(!narrow && narrow.Error() == ErrorCode::InvalidArgument);
}

// 정점 법선이 0이면 삼각형의 앞쪽이다. 뒤집힌 인스턴스도 앞쪽은 메시에서 정한 면이다.
TEST(BakeHlodMaterial_SupplyCameraWithoutNormals) {
    HlodSupplyFixture f;
    for (Vec3& normal : f.normals) {
        normal = Vec3(0.0f, 0.0f, 0.0f);
    }

    // 꼭짓점 순서가 지역 +Z에서 반시계 방향이므로 앞쪽은 지역 −Z다.
    REQUIRE(f.Read("CameraVector").IsOk());
    CHECK(Near(f.Vector(0), Vec3d(0.0, 0.0, -1.0)));
    f.SetMatrix(-4.0);
    REQUIRE(f.Read("CameraVector").IsOk());
    CHECK(Near(f.Vector(0), Vec3d(0.0, 0.0, 1.0)));
}

// 인스턴스 값은 성분마다 자기 번호를 보고, 없는 번호는 노드의 기본값이다.
TEST(BakeHlodMaterial_SupplyInstanceValues) {
    HlodSupplyFixture f;
    const float data[] = {1.0f, 2.0f, 3.0f};
    f.source.customData = data;
    f.source.random = 0.625f;
    REQUIRE(f.Read("PerInstanceRandom", false, true).IsOk());
    CHECK(f.Value(0) == 0.625f);

    const float scalarDefault[] = {9.0f};
    f.SetFloatArgument(1, scalarDefault);
    const struct {
        uint32 index;
        float expected;
    } cases[] = {{1, 2.0f}, {3, 9.0f}, {NumericLimits<uint32>::Max(), 9.0f}};
    for (const auto& item : cases) {
        f.SetUIntArgument(0, item.index);
        f.argumentCount = 2;
        REQUIRE(f.Read("PerInstanceCustomData", false, true).IsOk());
        CHECK(f.Value(0) == item.expected);
    }

    const float vectorDefault[] = {7.0f, 8.0f, 9.0f};
    f.SetUIntArgument(0, 1);
    f.SetFloatArgument(1, vectorDefault);
    REQUIRE(f.Read("PerInstanceCustomData3Vector", false, true).IsOk());
    CHECK(f.Value(0, 0) == 2.0f && f.Value(0, 1) == 3.0f && f.Value(0, 2) == 9.0f);
    f.source.customData = {};
    REQUIRE(f.Read("PerInstanceCustomData3Vector", false, true).IsOk());
    CHECK(f.Value(0, 0) == 7.0f && f.Value(0, 1) == 8.0f && f.Value(0, 2) == 9.0f);
}

// 조건이 굽기 전체에서 정해지면 고르지 않은 쪽은 훑지도 평가하지도 않는다.
TEST(BakeHlodMaterial_FixedSwitchSkipsOtherSide) {
    for (const bool isDeferred : {false, true}) {
        HlodProgramFixture f;
        f.facts.isDeferred = isDeferred;
        REQUIRE(f.table.BuildHlod(f.facts).IsOk());
        const IrValueId camera = f.Input("CameraVector", IrFloat(3), IrFrequency::Pixel);
        const IrValueId color = f.Color(0.25f, 0.5f, 0.75f);
        f.Surface("BaseColor", f.Switch("LightBakePass", camera, color));
        f.Surface("Emissive", f.Switch("RenderPathDeferred", color, camera));
        REQUIRE(f.Link().IsOk());
        // 카메라 벡터는 Forward+의 발광에만 닿는다.
        CHECK(f.scan.transform.HasValue() == !isDeferred);

        const uint32 no = 0;
        const uint32 deferred = isDeferred ? 1 : 0;
        uint32 vector[3];
        const float vectorValues[] = {2.0f, 3.0f, 4.0f};
        FillFloats(vector, vectorValues);
        f.inputs.Set("LightBakePass", &no, 1, 1);
        f.inputs.Set("RenderPathDeferred", &deferred, 1, 1);
        f.inputs.Set("CameraVector", vector, 3, 1);
        const BakeHlodSurface surface = f.Read();
        CHECK(Near(surface.baseColor, Vec3d(0.25, 0.5, 0.75)));
        CHECK(Near(surface.emissive, isDeferred ? Vec3d(0.25, 0.5, 0.75) : Vec3d(2.0, 3.0, 4.0)));
        CHECK(f.inputs.Calls("CameraVector") == (isDeferred ? 0u : 1u));
    }
}

// 표면 용도는 두 쪽을 모두 본다(지금 굽기의 진단과 키가 바뀌지 않는다).
TEST(BakeHlodMaterial_SurfaceUseKeepsBothSides) {
    HlodProgramFixture f;
    REQUIRE(f.table.Build(BakeMaterialUse::Surface).IsOk());
    const IrValueId color = f.Input("VertexColor", IrFloat(4), IrFrequency::Vertex);
    const uint8 xyz[] = {0, 1, 2};
    // 표면 용도에서는 LightBakePass가 참이다. 고르지 않는 거짓 쪽이 정점 색이다.
    f.Surface("BaseColor",
              f.Switch("LightBakePass", f.Color(0.0f, 0.0f, 0.0f), f.Swizzle(color, xyz)));
    REQUIRE(f.BuildModule(Span<const IrValueId>()));
    REQUIRE(ScanBakeMaterial(f.module, f.traits, f.table, f.scan).IsOk());
    CHECK(f.scan.readsInstance);
}

// 노멀의 공간과 뿌리를 정한다.
TEST(BakeHlodMaterial_NormalRoots) {
    {
        HlodProgramFixture f;
        f.Surface("Normal", f.Input("VertexNormal", IrFloat(3), IrFrequency::Pixel));
        REQUIRE(f.Link().IsOk());
        CHECK(f.program.roots.normal == NoIrValue);
        CHECK(f.program.roots.normalSpace == BakeHlodNormalSpace::Tangent);
        CHECK(!f.scan.transform.HasValue() && !f.scan.readsInstance);
    }

    {
        HlodProgramFixture f;
        const IrValueId arguments[] = {f.Color(0.0f, 0.6f, 0.8f)};
        f.Surface("Normal", f.Take(f.builder.Extern(ContextIndex("TransformTangentNormalToWorld"),
                                                    IrExternVariant::Current, IrFloat(3),
                                                    IrFrequency::Pixel, arguments)));
        REQUIRE(f.Link().IsOk());
        CHECK(f.program.roots.normalSpace == BakeHlodNormalSpace::Tangent);
        REQUIRE(f.program.roots.normal != NoIrValue);
        CHECK(f.module.Values()[f.program.roots.normal].op == IrOp::Constant);
        CHECK(!f.scan.transform.HasValue());
        const BakeHlodSurface surface = f.Read();
        CHECK(Near(surface.normal, Vec3d(0.0, 0.6, 0.8)));
        CHECK(surface.normalSpace == BakeHlodNormalSpace::Tangent);
    }

    HlodProgramFixture f;
    f.Surface("Normal", f.Color(0.0f, 3.0f, 4.0f));
    REQUIRE(f.Link().IsOk());
    CHECK(f.program.roots.normalSpace == BakeHlodNormalSpace::World);
    const BakeHlodSurface surface = f.Read();
    CHECK(Near(surface.normal, Vec3d(0.0, 0.6, 0.8)));
    CHECK(surface.normalSpace == BakeHlodNormalSpace::World);
}

// 형이 틀린 결과는 계약 위반이다. Masked가 아니면 mask를 읽지 않는다.
TEST(BakeHlodMaterial_RootChecks) {
    {
        HlodProgramFixture f;
        f.Surface("BaseColor", f.Float(1.0f));
        REQUIRE(f.BuildModule(Span<const IrValueId>()));
        const auto roots = FindBakeHlodRoots(f.module, f.traits);
        CHECK(!roots && roots.Error() == ErrorCode::InvalidArgument);
        REQUIRE(ScanBakeMaterial(f.module, f.traits, f.table, f.scan).IsOk());
        CHECK(f.scan.contract.HasValue());
    }

    const struct {
        BlendMode blendMode;
        bool readsMask;
    } cases[] = {{BlendMode::Masked, true}, {BlendMode::Opaque, false}};
    for (const auto& item : cases) {
        HlodProgramFixture f;
        f.traits.blendMode = item.blendMode;
        f.Extra(IrEntry::OpacityMask, "OpacityMask", f.Float(0.1f));
        REQUIRE(f.Link().IsOk());
        CHECK((f.program.roots.opacityMask != NoIrValue) == item.readsMask);
        IrValueId list[BakeHlodRoots::Count];
        CHECK(f.program.roots.List(list) == (item.readsMask ? 1u : 0u));
    }
}

// 머티리얼이 읽는 custom primitive data의 값이 같을 때만 나눠 쓴다. opacity mask만 읽어도 같다.
TEST(BakeHlodMaterial_CanShare) {
    constexpr uint32 DataIndex = 3;
    BakeSupplyInstance first;
    BakeSupplyInstance second;
    {
        HlodProgramFixture f;
        const IrValueId arguments[] = {f.UInt(DataIndex), f.Float(0.0f)};
        f.Extra(
            IrEntry::OpacityMask, "OpacityMask",
            f.Take(f.builder.Extern(ContextIndex("CustomPrimitiveData"), IrExternVariant::Current,
                                    IrFloat(1), IrFrequency::Instance, arguments)));
        REQUIRE(f.Link().IsOk());
        CHECK(f.scan.customPrimitiveData == uint64{1} << DataIndex);
        CHECK(f.program.CanShare(first, second));
        second.customPrimitiveData[DataIndex + 1] = 1.0f;
        CHECK(f.program.CanShare(first, second));
        second.customPrimitiveData[DataIndex] = 1.0f;
        CHECK(!f.program.CanShare(first, second));
        // 견주는 것은 bit다.
        second.customPrimitiveData[DataIndex] = -0.0f;
        CHECK(!f.program.CanShare(first, second));
    }

    // 카메라 벡터를 읽으면 값이 같아도 나누지 않는다.
    HlodProgramFixture f;
    f.Surface("Emissive", f.Input("CameraVector", IrFloat(3), IrFrequency::Pixel));
    REQUIRE(f.Link().IsOk());
    CHECK(!f.program.CanShare(first, first));
}

// 없는 결과는 셰이더의 기본값이다.
TEST(BakeHlodMaterial_ReadDefaults) {
    HlodProgramFixture f;
    f.Surface("Metallic", f.Float(0.25f));
    REQUIRE(f.Link().IsOk());
    const BakeHlodSurface surface = f.Read();
    CHECK(surface.metallic == 0.25f);
    CHECK(Near(surface.baseColor, Vec3d::Zero()) && Near(surface.emissive, Vec3d::Zero()));
    CHECK(surface.specular == 0.5f && surface.roughness == 0.5f);
    CHECK(surface.ambientOcclusion == 1.0f && surface.opacityMask == 1.0f);
    CHECK(Near(surface.normal, Vec3d(0.0, 0.0, 1.0)) && !surface.isUnlit);
}

// 범위 밖 값과 NaN을 자르고, mask는 잘림 기준으로 0이나 1이 된다.
TEST(BakeHlodMaterial_ReadClamps) {
    constexpr uint32 QuietNaNBits = 0x7fc00000u;
    const float notANumber = FloatOf(QuietNaNBits);
    HlodProgramFixture f;
    f.Surface("BaseColor", f.Color(-1.0f, 2.0f, notANumber));
    f.Surface("Emissive", f.Color(-1.0f, 50.0f, notANumber));
    f.Surface("Roughness", f.Float(7.0f));
    f.Surface("AmbientOcclusion", f.Float(-7.0f));
    f.Surface("Normal", f.Color(0.0f, 0.0f, 0.0f));
    REQUIRE(f.Link().IsOk());
    const BakeHlodSurface surface = f.Read();
    CHECK(Near(surface.baseColor, Vec3d(0.0, 1.0, 0.0)));
    CHECK(Near(surface.emissive, Vec3d(0.0, 50.0, 0.0)));
    CHECK(surface.roughness == 1.0f && surface.ambientOcclusion == 0.0f);
    // 길이 0인 world 노멀은 접선 공간 (0, 0, 1)이다.
    CHECK(Near(surface.normal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(surface.normalSpace == BakeHlodNormalSpace::Tangent);

    const struct {
        float mask;
        float expected;
    } cases[] = {{0.49f, 0.0f}, {0.5f, 1.0f}, {2.0f, 1.0f}};
    for (const auto& item : cases) {
        HlodProgramFixture masked;
        masked.traits.opacityMaskClipValue = 0.5f;
        masked.Extra(IrEntry::OpacityMask, "OpacityMask", masked.Float(item.mask));
        REQUIRE(masked.Link().IsOk());
        CHECK(masked.Read().opacityMask == item.expected);
    }
}

// 뒷면 노멀은 재질 공간(tangentSpaceNormal)의 양면 머티리얼만 뒤집는다.
TEST(BakeHlodMaterial_ReadBackFaceNormal) {
    const struct {
        bool tangentSpaceNormal;
        bool twoSided;
        bool isFlipped;
    } cases[] = {{true, true, true}, {true, false, false}, {false, true, false}};
    for (const auto& item : cases) {
        HlodProgramFixture f;
        f.traits.tangentSpaceNormal = item.tangentSpaceNormal;
        f.traits.twoSided = item.twoSided;
        f.Surface("Normal", f.Color(0.0f, 0.6f, 0.8f));
        REQUIRE(f.Link().IsOk());
        const Vec3d normal(0.0, 0.6, 0.8);
        CHECK(Near(f.Read(true).normal, normal));
        CHECK(Near(f.Read(false).normal, item.isFlipped ? -normal : normal));
    }
}

// Unlit은 발광만 있다. shading model 결과가 있으면 점마다 그 값을 본다.
TEST(BakeHlodMaterial_ReadUnlit) {
    const ShadingModel models[] = {ShadingModel::Unlit, ShadingModel::DefaultLit};
    for (const ShadingModel model : models) {
        for (const bool hasResult : {false, true}) {
            HlodProgramFixture f;
            f.Surface("BaseColor", f.Color(1.0f, 1.0f, 1.0f));
            f.Surface("Emissive", f.Color(2.0f, 3.0f, 4.0f));
            if (hasResult) {
                f.Surface("ShadingModel", f.UInt(static_cast<uint32>(model)));
            }

            REQUIRE(f.BuildModule(Span<const IrValueId>()));
            // 결과가 있으면 집합은 여럿이다.
            const uint32 both = (1u << static_cast<uint32>(ShadingModel::Unlit)) |
                                (1u << static_cast<uint32>(ShadingModel::DefaultLit));
            f.module.SetShadingModels(hasResult ? both : 1u << static_cast<uint32>(model));
            f.program.module = &f.module;
            f.program.table = &f.table;
            REQUIRE(ScanBakeMaterial(f.module, f.traits, f.table, f.scan).IsOk());
            f.program.scan = &f.scan;
            REQUIRE(LinkBakeHlodProgram(f.program, f.traits).IsOk());
            const BakeHlodSurface surface = f.Read();
            const bool isUnlit = model == ShadingModel::Unlit;
            CHECK(surface.isUnlit == isUnlit);
            CHECK(Near(surface.baseColor, isUnlit ? Vec3d::Zero() : Vec3d(1.0, 1.0, 1.0)));
            CHECK(surface.specular == (isUnlit ? 0.0f : 0.5f));
            CHECK(Near(surface.emissive, Vec3d(2.0, 3.0, 4.0)));
        }
    }
}

} // namespace bake_hlod_material_tests_file
