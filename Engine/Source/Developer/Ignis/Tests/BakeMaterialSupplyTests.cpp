// 머티리얼 입력 공급 시험이다(Docs/Design/Ignis 14.9.3절 "시험(IG4a3a)" — CPU 단독): 값 출처
// 테이블, 기하·인스턴스·격자 값, 상수·통과·형별 기본값, 계약 위반, 평가기와 이은 대표 노멀·격자
// 값.
#include "../Private/Material/BakeSupplyCanvas.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"

#include <Base/InitializerList.h>

using namespace rocks;
namespace bake_material_supply_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

// 정규화한 값의 절대 오차다.
constexpr float UnitTolerance = 1.0e-6f;
// 역행렬을 지난 위치의 절대 오차(cm)다.
constexpr float InverseTolerance = 1.0e-4f;
// quad 1(삼각형 1)의 칸이다.
constexpr uint32 SecondQuadLane = 2;
// 칸 (3, 1)이다(quad 1의 오른쪽 아래).
constexpr uint32 InnerLane = BakeMaterialGridSide + 3;

BakeContextRule RuleOf(StringView name) noexcept {
    return ContextRule(ContextIndex(name));
}

bool IsInvalid(const Result<void>& result) noexcept {
    return !result && result.Error() == ErrorCode::InvalidArgument;
}

} // namespace

// 출처 테이블: 248칸의 상태와 출처가 짝이 맞고, 적은 상수는 형별 기본값과 다르다.
TEST(BakeMaterialSupply_SourceTable) {
    const Span<const MaterialContextValue> values = MaterialContextValues();
    SystemAllocator allocator;
    BakeContextTable table(allocator);
    CHECK(table.Size() == 0);
    REQUIRE(table.Build(BakeMaterialUse::Surface).IsOk());
    REQUIRE(table.Size() == values.Size());
    uint32 counts[static_cast<usize>(BakeContextSource::Sky) + 1] = {};
    for (usize index = 0; index < values.Size(); ++index) {
        const BakeContextRule& rule = table.Rule(index);
        const MaterialContextValue& value = values[index];
        ++counts[static_cast<usize>(rule.source)];
        CHECK((rule.status == BakeMaterialStatus::Unsupported) ==
              (rule.source == BakeContextSource::Unsupported));
        const bool hasField = rule.source == BakeContextSource::Geometry ||
                              rule.source == BakeContextSource::Primitive ||
                              rule.source == BakeContextSource::View;
        CHECK(hasField == (rule.field != BakeContextField::None));
        // 인스턴스 자료를 읽는 출처는 인스턴스 값이다(TexCoord는 채널이 정한다).
        const bool reads = rule.source == BakeContextSource::Primitive ||
                           (rule.source == BakeContextSource::Geometry &&
                            rule.field != BakeContextField::TexCoord);
        CHECK(!reads || rule.instance);
        if (rule.source == BakeContextSource::PassThrough) {
            CHECK(value.argumentCount == 1);
        }

        if (rule.source == BakeContextSource::Constant) {
            bool differs = false;
            for (uint32 component = 0; component < BakeContextComponents; ++component) {
                differs =
                    differs || rule.constant[component] != value.defaultValue.values[component];
            }

            CHECK(differs);
        }
    }

    CHECK(counts[static_cast<usize>(BakeContextSource::Constant)] == 13);
    CHECK(counts[static_cast<usize>(BakeContextSource::PassThrough)] == 17);
    CHECK(counts[static_cast<usize>(BakeContextSource::Geometry)] == 20);
    CHECK(counts[static_cast<usize>(BakeContextSource::Primitive)] == 43);
    CHECK(counts[static_cast<usize>(BakeContextSource::View)] == 10);
    // 출처 이름이 문맥 값 테이블에 없으면 여기가 늘고 위의 수가 준다.
    CHECK(counts[static_cast<usize>(BakeContextSource::TypeDefault)] == 114);
    CHECK(counts[static_cast<usize>(BakeContextSource::Evaluator)] == 1);
    CHECK(counts[static_cast<usize>(BakeContextSource::Unsupported)] == 30);
    CHECK(RuleOf("PixelNormal").source == BakeContextSource::Evaluator);
    CHECK(RuleOf("Time").source == BakeContextSource::TypeDefault);
    CHECK(RuleOf("PixelPosition").perLane && RuleOf("ScreenPosition").perLane);
    CHECK(RuleOf("WorldPosition").perLane && RuleOf("TransformTangentVectorToWorld").perLane);
    CHECK(!RuleOf("ViewSize").perLane && !RuleOf("ObjectBounds").perLane);
    CHECK(!RuleOf("TwoSidedSign").perLane);
}

// 상수 출처 13개의 값(14.9.3절 "값 출처 테이블").
TEST(BakeMaterialSupply_ConstantValues) {
    struct Expected {
        StringView name;
        uint32 components;
        float values[BakeContextComponents];
    };

    const Expected expected[] = {
        {"LightVector", 3, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"CameraVector", 3, {0.0f, 0.0f, 1.0f, 0.0f}},
        {"ReflectionVector", 3, {0.0f, 0.0f, -1.0f, 0.0f}},
        {"DecalColor", 4, {1.0f, 1.0f, 1.0f, 1.0f}},
        {"EyeAdaptation", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"IsOrthographic", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"ResolutionFraction", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"ResolutionFractionInverse", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"PreExposure", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"OneOverPreExposure", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"TemporalSampleCount", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
        {"TwoSidedSign", 1, {1.0f, 0.0f, 0.0f, 0.0f}},
    };
    SupplyFixture f;
    BakeMaterialSupply supply(f.table, f.values, f.view);
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    for (const Expected& item : expected) {
        CHECK(RuleOf(item.name).source == BakeContextSource::Constant);
        REQUIRE(f.Call(supply, item.name, f.Grid(), true).IsOk());
        REQUIRE(f.width == item.components);
        CHECK(f.Matches(0, Span<const float>(item.values, item.components)));
    }

    // 하나 남은 상수는 Bool이다.
    CHECK(RuleOf("LightBakePass").source == BakeContextSource::Constant);
    REQUIRE(f.Call(supply, "LightBakePass", f.Grid(), true).IsOk());
    CHECK(f.words[0] == 1);
}

// 상수·통과·형별 기본값.
TEST(BakeMaterialSupply_ConstantsAndDefaults) {
    SupplyFixture f;
    BakeMaterialSupply supply(f.table, f.values, f.view);
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    const BakeMaterialBatch batch = f.Grid();

    REQUIRE(f.Call(supply, "TwoSidedSign", batch).IsOk());
    CHECK(f.Value(0) == 1.0f && f.Value(BakeMaterialLanes - 1) == 1.0f);
    const float reflection[] = {0.0f, 0.0f, -1.0f};
    REQUIRE(f.Call(supply, "ReflectionVector", batch, true).IsOk());
    CHECK(f.Matches(0, reflection));
    const float light[] = {1.0f, 0.0f, 0.0f};
    REQUIRE(f.Call(supply, "LightVector", batch).IsOk());
    CHECK(f.Matches(1, light));
    const float white[] = {1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(f.Call(supply, "DecalColor", batch).IsOk());
    CHECK(f.Matches(1, white));
    REQUIRE(f.Call(supply, "LightBakePass", batch, true).IsOk());
    CHECK(f.words[0] == 1);

    // 형별 기본값: Float 0, Bool 거짓, 행렬 단위 행렬, defaultArgument. 흐려짐은 기본값이 1이다.
    REQUIRE(f.Call(supply, "PerInstanceFadeAmount", batch, true).IsOk());
    CHECK(f.Value(0) == 1.0f);
    REQUIRE(f.Call(supply, "DistanceCullFade", batch, true).IsOk());
    CHECK(f.Value(0) == 1.0f);
    REQUIRE(f.Call(supply, "Time", batch, true).IsOk());
    CHECK(f.words[0] == 0);
    f.words[0] = 1;
    REQUIRE(f.Call(supply, "ShadowPass", batch, true).IsOk());
    CHECK(f.words[0] == 0);
    REQUIRE(f.Call(supply, "CameraViewToTranslatedWorld", batch, true).IsOk());
    for (uint32 element = 0; element < MaxSupplyWords; ++element) {
        CHECK(f.Value(0, element) == (element % 5 == 0 ? 1.0f : 0.0f));
    }

    f.SetUIntArgument(0, 3);
    const float custom[] = {0.625f};
    f.SetFloatArgument(1, custom);
    REQUIRE(f.Call(supply, "PerInstanceCustomData", batch, true).IsOk());
    CHECK(f.Value(0) == 0.625f);
    f.argumentCount = 1;
    CHECK(f.Call(supply, "PerInstanceCustomData", batch, true).Error() == ErrorCode::TypeMismatch);

    // 통과: 같은 폭은 bit 그대로, Float3 → Double3은 tile·offset으로 나눈다.
    const float vector[] = {-0.0f, 2.5f, 3000000.0f};
    f.SetFloatArgument(0, vector);
    REQUIRE(f.Call(supply, "TransformViewVectorToTranslatedWorld", batch, true).IsOk());
    for (uint32 component = 0; component < 3; ++component) {
        CHECK(f.words[component] == Bits(vector[component]));
    }

    REQUIRE(f.Call(supply, "TransformParticlePositionToWorld", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, Vec3d(0.0, 2.5, 3000000.0)));
    CHECK(FloatOf(f.words[4]) == 1.0f);
    // Double3 인자 → Float3은 합친 float다.
    f.SetDoubleArgument(0, Vec3d(-1.5, 2.5, 3000000.0));
    REQUIRE(f.Call(supply, "TransformWorldPositionToParticle", batch, true).IsOk());
    const float combined[] = {-1.5f, 2.5f, 3000000.0f};
    CHECK(f.Matches(0, combined));
    // 인자 폭이 성분 수와 맞지 않으면 TypeMismatch다.
    f.SetUIntArgument(0, 0);
    CHECK(f.Call(supply, "TransformParticlePositionToWorld", batch, true).Error() ==
          ErrorCode::TypeMismatch);
}

// 표본점 기하 값: 픽셀 단계 보간(정규화하지 않음), 부호 보간, 접선 기저 변환.
TEST(BakeMaterialSupply_GeometryInterpolated) {
    SupplyFixture f;
    BakeMaterialSupply supply = f.InstanceSupply();
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    const BakeMaterialBatch batch = f.Grid();

    const float local[] = {5.0f, 2.5f, 0.0f};
    const StringView localNames[] = {"LocalPosition", "LocalPositionNoShaderOffsets",
                                     "PrimitivePosition", "PrimitivePositionNoShaderOffsets",
                                     "PreSkinnedPosition"};
    for (const StringView name : localNames) {
        REQUIRE(f.Call(supply, name, batch).IsOk());
        CHECK(f.Matches(0, local));
    }

    // 삼각형 1(정점 0·2·3): ¼ · (10, 10) + ¼ · (0, 10).
    const float second[] = {2.5f, 5.0f, 0.0f};
    REQUIRE(f.Call(supply, "LocalPosition", batch).IsOk());
    CHECK(f.Matches(SecondQuadLane, second));

    // x → (0, 2, 0), y → (−3, 0, 0), 이동 (100, 200, 300).
    REQUIRE(f.Call(supply, "WorldPosition", batch).IsOk());
    CHECK(f.MatchesDouble(0, Vec3d(92.5, 210.0, 300.0)));
    const float world[] = {92.5f, 210.0f, 300.0f};
    REQUIRE(f.Call(supply, "TranslatedWorldPosition", batch).IsOk());
    CHECK(f.Matches(0, world));

    // 크기를 뺀 기저이고 보간 뒤 길이가 1이 아니다.
    const float normal[] = {0.0f, 0.25f, 0.75f};
    REQUIRE(f.Call(supply, "VertexNormal", batch).IsOk());
    CHECK(f.Matches(0, normal));
    const float tangent[] = {-0.25f, 0.75f, 0.0f};
    REQUIRE(f.Call(supply, "VertexTangent", batch).IsOk());
    CHECK(f.Matches(0, tangent));
    REQUIRE(f.Call(supply, "UnMirrored", batch).IsOk());
    CHECK(f.Value(0) == 0.5f);
    const float localNormal[] = {0.25f, 0.0f, 0.75f};
    REQUIRE(f.Call(supply, "PreSkinnedNormal", batch).IsOk());
    CHECK(f.Matches(0, localNormal));

    // 쌍법선 = cross(N′, T′) × 부호.
    const float basis[] = {-0.25f, 0.75f, 0.0f, -0.28125f, -0.09375f, 0.03125f, 0.0f, 0.25f, 0.75f};
    REQUIRE(f.Call(supply, "TangentToWorld", batch).IsOk());
    CHECK(f.Matches(0, basis));

    const float vector[] = {1.0f, 2.0f, 3.0f};
    f.SetFloatArgument(0, vector);
    const float toWorld[] = {-0.8125f, 1.3125f, 2.3125f};
    REQUIRE(f.Call(supply, "TransformTangentVectorToWorld", batch).IsOk());
    CHECK(f.Matches(0, toWorld));
    const float toTangent[] = {1.25f, -0.375f, 2.75f};
    REQUIRE(f.Call(supply, "TransformWorldVectorToTangent", batch).IsOk());
    CHECK(f.Matches(0, toTangent));
    REQUIRE(f.Call(supply, "TransformTangentNormalToWorld", batch).IsOk());
    const Vec3 unit = Vec3(toWorld[0], toWorld[1], toWorld[2]).NormalizedOr(Vec3::Zero());
    const float expectedUnit[] = {unit.x, unit.y, unit.z};
    CHECK(f.Matches(0, expectedUnit, UnitTolerance));

    f.argumentCount = 0;
    const float lightmap[] = {0.5f, 0.375f};
    REQUIRE(f.Call(supply, "LightmapUvs", batch).IsOk());
    CHECK(f.Matches(0, lightmap));
    const float color[] = {0.25f, 0.25f, 0.0f, 0.75f};
    REQUIRE(f.Call(supply, "VertexColor", batch).IsOk());
    CHECK(f.Matches(0, color));

    // 이전 프레임 변형은 현재 값과 같다.
    f.variant = IrExternVariant::Previous;
    REQUIRE(f.Call(supply, "LocalPosition", batch).IsOk());
    CHECK(f.Matches(0, local));
}

// 정점 단계(꼭짓점 값)와 정점 묶음(그 정점 값), UV 채널 규칙, 정점 색 없음, 음수 행렬식.
TEST(BakeMaterialSupply_GeometryVertices) {
    SupplyFixture f;
    f.SetMatrix(-4.0);
    BakeMaterialSupply supply = f.InstanceSupply();
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());

    // 채널 5는 마지막 채널(1)이다.
    f.SetUIntArgument(0, 5);
    REQUIRE(f.Call(supply, "TexCoord", f.Grid(1)).IsOk());
    const float first[] = {0.75f, 0.25f};
    const float second[] = {0.75f, 0.75f};
    CHECK(f.Matches(0, first) && f.Matches(SecondQuadLane, second));
    f.SetUIntArgument(0, 0);
    REQUIRE(f.Call(supply, "TexCoord", f.Grid(1)).IsOk());
    const float base[] = {1.0f, 0.0f};
    CHECK(f.Matches(0, base));
    // 격자 묶음의 픽셀 단계 TexCoord는 평가기가 채운다.
    CHECK(IsInvalid(f.Call(supply, "TexCoord", f.Grid())));

    f.argumentCount = 0;
    REQUIRE(f.Call(supply, "UnMirrored", f.Grid(0)).IsOk());
    CHECK(f.Value(0) == -1.0f);
    REQUIRE(f.Call(supply, "UnMirrored", f.Grid(2)).IsOk());
    CHECK(f.Value(0) == 1.0f && f.Value(SecondQuadLane) == -1.0f);

    // 정점 묶음: 칸 lane은 정점 lane % 4다.
    REQUIRE(supply.SetPlace(f.VertexPlace()).IsOk());
    REQUIRE(f.Call(supply, "LocalPosition", f.VertexBatch()).IsOk());
    const float corner[] = {10.0f, 10.0f, 0.0f};
    CHECK(f.Matches(2, corner));
    const float down[] = {0.0f, 0.0f, -1.0f};
    REQUIRE(f.Call(supply, "VertexNormal", f.VertexBatch()).IsOk());
    CHECK(f.Matches(0, down));

    // 정점 색과 UV가 없는 메시다.
    f.mesh.colors = Span<const Vec4>();
    f.mesh.texCoordChannels = 0;
    f.mesh.texCoords = Span<const Vec2>();
    REQUIRE(supply.SetPlace(f.VertexPlace()).IsOk());
    REQUIRE(f.Call(supply, "VertexColor", f.VertexBatch()).IsOk());
    const float white[] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(f.Matches(1, white));
    f.SetUIntArgument(0, 0);
    REQUIRE(f.Call(supply, "TexCoord", f.VertexBatch()).IsOk());
    const float zero[] = {0.0f, 0.0f};
    CHECK(f.Matches(2, zero));
}

// 인스턴스 값: bounds·위치·행렬과 변환 함수형.
TEST(BakeMaterialSupply_Primitive) {
    SupplyFixture f;
    BakeMaterialSupply supply = f.InstanceSupply();
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    const BakeMaterialBatch batch = f.Grid();

    // world bounds 중심은 Actor 위치가 아니다.
    REQUIRE(f.Call(supply, "ObjectPosition", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, Vec3d(94.0, 202.0, 312.0)));
    REQUIRE(f.Call(supply, "ActorPosition", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, Vec3d(100.0, 200.0, 300.0)));
    const float center[] = {94.0f, 202.0f, 312.0f};
    REQUIRE(f.Call(supply, "ObjectTranslatedPosition", batch, true).IsOk());
    CHECK(f.Matches(0, center));

    const float extent[] = {6.0f, 2.0f, 12.0f};
    REQUIRE(f.Call(supply, "ObjectBounds", batch, true).IsOk());
    CHECK(f.Matches(0, extent));
    const float up[] = {0.0f, 0.0f, 1.0f};
    REQUIRE(f.Call(supply, "ObjectOrientation", batch, true).IsOk());
    CHECK(f.Matches(0, up));
    // 구 반지름 × 최대 축 크기, bounds 대각선보다 크면 대각선이다.
    REQUIRE(f.Call(supply, "ObjectRadius", batch, true).IsOk());
    CHECK(f.Value(0) == 4.0f);
    f.instance.sphereRadius = 10.0;
    REQUIRE(f.Call(supply, "ObjectRadius", batch, true).IsOk());
    const float diagonal[] = {Vec3(6.0f, 2.0f, 12.0f).Length()};
    CHECK(f.Matches(0, diagonal, UnitTolerance));

    const float half[] = {1.0f, 2.0f, 3.0f};
    const float full[] = {2.0f, 4.0f, 6.0f};
    const float low[] = {0.0f, 0.0f, 0.0f};
    const StringView halves[] = {"ObjectLocalBoundsHalf", "InstanceLocalBoundsHalf",
                                 "PreSkinnedLocalBoundsHalf"};
    for (const StringView name : halves) {
        REQUIRE(f.Call(supply, name, batch, true).IsOk());
        CHECK(f.Matches(0, half));
    }

    REQUIRE(f.Call(supply, "ObjectLocalBoundsFull", batch, true).IsOk());
    CHECK(f.Matches(0, full));
    REQUIRE(f.Call(supply, "InstanceLocalBoundsMin", batch, true).IsOk());
    CHECK(f.Matches(0, low));
    REQUIRE(f.Call(supply, "PreSkinnedLocalBoundsMax", batch, true).IsOk());
    CHECK(f.Matches(0, full));

    REQUIRE(f.Call(supply, "LocalToWorldDouble", batch, true).IsOk());
    for (uint32 element = 0; element < MaxSupplyWords; ++element) {
        CHECK(f.Value(0, element) == static_cast<float>(f.instance.localToWorld.m[element]));
    }

    REQUIRE(f.Call(supply, "WorldToLocal", batch, true).IsOk());
    for (uint32 element = 0; element < MaxSupplyWords; ++element) {
        CHECK(f.Value(0, element) == static_cast<float>(f.instance.worldToLocal.m[element]));
    }

    // 변환 왕복이다. 좁은 인자는 좁은 결과다.
    const float vector[] = {1.0f, 2.0f, 3.0f};
    f.SetFloatArgument(0, vector);
    const float moved[] = {-6.0f, 2.0f, 12.0f};
    REQUIRE(f.Call(supply, "TransformLocalVectorToWorld", batch, true).IsOk());
    CHECK(f.Matches(0, moved));
    REQUIRE(f.Call(supply, "TransformInstanceVectorToTranslatedWorld", batch, true).IsOk());
    CHECK(f.Matches(0, moved));
    REQUIRE(f.Call(supply, "TransformInstancePositionToWorld", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, Vec3d(94.0, 202.0, 312.0)));
    f.SetFloatArgument(0, moved);
    REQUIRE(f.Call(supply, "TransformWorldVectorToLocal", batch, true).IsOk());
    CHECK(f.Matches(0, vector, InverseTolerance));
    f.SetDoubleArgument(0, Vec3d(94.0, 202.0, 312.0));
    REQUIRE(f.Call(supply, "TransformWorldPositionToLocal", batch, true).IsOk());
    CHECK(f.Matches(0, vector, InverseTolerance));
    f.SetFloatArgument(0, center);
    REQUIRE(f.Call(supply, "TransformTranslatedWorldPositionToInstance", batch, true).IsOk());
    CHECK(f.Matches(0, vector, InverseTolerance));
    f.SetUIntArgument(0, 0);
    CHECK(f.Call(supply, "TransformWorldPositionToLocal", batch, true).Error() ==
          ErrorCode::TypeMismatch);
}

// custom primitive data: 인자 번호부터 읽고, 끝을 넘는 성분은 0이다.
TEST(BakeMaterialSupply_CustomPrimitiveData) {
    SupplyFixture f;
    for (uint32 index = 0; index < 36; ++index) {
        f.instance.customPrimitiveData[index] = static_cast<float>(index) + 0.5f;
    }

    BakeMaterialSupply supply = f.InstanceSupply();
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    for (const bool isNarrow : {false, true}) {
        f.SetUIntArgument(0, 35);
        REQUIRE(f.Call(supply, "CustomPrimitiveData1", f.Grid(), isNarrow).IsOk());
        CHECK(f.Value(0) == 35.5f);
        f.SetUIntArgument(0, 2);
        REQUIRE(f.Call(supply, "CustomPrimitiveData4", f.Grid(), isNarrow).IsOk());
        const float middle[] = {2.5f, 3.5f, 4.5f, 5.5f};
        CHECK(f.Matches(0, middle));
        f.SetUIntArgument(0, 34);
        REQUIRE(f.Call(supply, "CustomPrimitiveData4", f.Grid(), isNarrow).IsOk());
        const float last[] = {34.5f, 35.5f, 0.0f, 0.0f};
        CHECK(f.Matches(0, last));
        f.SetUIntArgument(0, 36);
        REQUIRE(f.Call(supply, "CustomPrimitiveData1", f.Grid(), isNarrow).IsOk());
        CHECK(f.Value(0) == 0.0f);
    }

    f.argumentCount = 0;
    CHECK(f.Call(supply, "CustomPrimitiveData1", f.Grid()).Error() == ErrorCode::TypeMismatch);
    // 재질 공간에는 물체가 없다.
    BakeMaterialSupply flat(f.table, f.values, f.view);
    REQUIRE(flat.SetPlace(f.GridPlace()).IsOk());
    f.SetUIntArgument(0, 0);
    CHECK(IsInvalid(f.Call(flat, "CustomPrimitiveData1", f.Grid())));
}

// 격자 값과 번역 대상 값: texel 중심, 정점 단계의 꼭짓점 위치, 정점 묶음 n = 1.
TEST(BakeMaterialSupply_View) {
    SupplyFixture f;
    BakeMaterialSupply supply = f.InstanceSupply();
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    const float size[] = {32.0f, 32.0f};
    REQUIRE(f.Call(supply, "ViewSize", f.Grid(), true).IsOk());
    CHECK(f.Matches(0, size));
    const float texel[] = {1.0f / 32.0f, 1.0f / 32.0f};
    REQUIRE(f.Call(supply, "SceneTexelSize", f.Grid(), true).IsOk());
    CHECK(f.Matches(0, texel));

    const float pixel[] = {3.5f, 5.5f};
    REQUIRE(f.Call(supply, "PixelPosition", f.Grid()).IsOk());
    CHECK(f.Matches(InnerLane, pixel));
    const float position[] = {3.5f, 5.5f, 0.0f, 1.0f};
    REQUIRE(f.Call(supply, "SvPosition", f.Grid()).IsOk());
    CHECK(f.Matches(InnerLane, position));
    const float uv[] = {3.5f / 32.0f, 5.5f / 32.0f};
    REQUIRE(f.Call(supply, "ViewportUv", f.Grid()).IsOk());
    CHECK(f.Matches(InnerLane, uv));
    const float screen[] = {7.0f / 32.0f - 1.0f, 1.0f - 11.0f / 32.0f, 0.0f, 1.0f};
    REQUIRE(f.Call(supply, "ScreenPosition", f.Grid()).IsOk());
    CHECK(f.Matches(InnerLane, screen));
    // 칸마다 다른 값은 좁은 칸에 쓰지 않는다.
    CHECK(IsInvalid(f.Call(supply, "PixelPosition", f.Grid(), true)));

    // 정점 단계는 라이트맵 UV × 한 변이다.
    const float corner[] = {24.0f, 8.0f};
    REQUIRE(f.Call(supply, "PixelPosition", f.Grid(1)).IsOk());
    CHECK(f.Matches(0, corner));

    REQUIRE(supply.SetPlace(f.VertexPlace()).IsOk());
    const float middle[] = {0.5f, 0.5f};
    REQUIRE(f.Call(supply, "PixelPosition", f.VertexBatch()).IsOk());
    CHECK(f.Matches(3, middle));
    const float one[] = {1.0f, 1.0f};
    REQUIRE(f.Call(supply, "ViewSize", f.VertexBatch(), true).IsOk());
    CHECK(f.Matches(0, one));

    f.view.deferred = false;
    f.view.capabilityTier = shader::ShaderCapabilityTier::Sm5;
    const StringView flags[] = {"RenderPathDeferred", "RenderPathForwardPlus", "CapabilityTierSm5",
                                "CapabilityTierSm6"};
    const uint32 expected[] = {0, 1, 1, 0};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(f.Call(supply, flags[index], f.VertexBatch(), true).IsOk());
        CHECK(f.words[0] == expected[index]);
    }
}

// 재질 공간: 캔버스 꼭짓점 UV와 격자 위치, 막는 값.
TEST(BakeMaterialSupply_MaterialSpace) {
    SupplyFixture f;
    BakeMaterialSupply supply(f.table, f.values, f.view);
    REQUIRE(supply.SetPlace(f.GridPlace()).IsOk());
    f.SetUIntArgument(0, 0);
    REQUIRE(f.Call(supply, "TexCoord", f.Grid(1)).IsOk());
    const float first[] = {1.0f, 0.0f};
    const float second[] = {1.0f, 1.0f};
    CHECK(f.Matches(0, first) && f.Matches(SecondQuadLane, second));
    f.SetUIntArgument(0, 1);
    CHECK(IsInvalid(f.Call(supply, "TexCoord", f.Grid(1))));
    f.argumentCount = 0;

    const float corner[] = {32.0f, 0.0f};
    REQUIRE(f.Call(supply, "PixelPosition", f.Grid(1)).IsOk());
    CHECK(f.Matches(0, corner));
    const StringView blocked[] = {"WorldPosition", "LightmapUvs", "ObjectBounds", "PixelNormal",
                                  "SceneDepthAt"};
    for (const StringView name : blocked) {
        CHECK(IsInvalid(f.Call(supply, name, f.Grid())));
    }

    CHECK(IsInvalid(supply.SetPlace(f.VertexPlace())));
    CHECK(IsInvalid(f.Call(supply, "TwoSidedSign", f.Grid())));
}

// 자리 검사: 번호가 메시·캔버스 밖이거나 묶음 종류와 다르면 InvalidArgument다.
TEST(BakeMaterialSupply_Place) {
    SupplyFixture f;
    BakeMaterialSupply supply = f.InstanceSupply();
    CHECK(IsInvalid(f.Call(supply, "TwoSidedSign", f.Grid())));
    CHECK(IsInvalid(supply.SetPlace(BakeSupplyPlace{})));
    BakeSupplyPlace both = f.GridPlace();
    both.vertices = f.vertices;
    CHECK(IsInvalid(supply.SetPlace(both)));
    BakeSupplyPlace few;
    few.quads = Span<const BakeSupplyQuad>(f.quads, BakeMaterialQuads - 1);
    CHECK(IsInvalid(supply.SetPlace(few)));

    f.quads[3].triangle = 2;
    CHECK(IsInvalid(supply.SetPlace(f.GridPlace())));
    f.quads[3].triangle = 1;
    f.quads[3].texelX = 7;
    CHECK(IsInvalid(supply.SetPlace(f.GridPlace())));
    f.quads[3].texelX = 6;
    CHECK(supply.SetPlace(f.GridPlace()).IsOk());
    CHECK(IsInvalid(f.Call(supply, "TwoSidedSign", f.VertexBatch())));
    // 픽셀 단계 보간에는 무게중심이 있어야 한다.
    BakeMaterialBatch bare = f.Grid();
    bare.barycentrics = nullptr;
    CHECK(IsInvalid(f.Call(supply, "LocalPosition", bare)));

    f.indices[4] = SupplyVertices;
    CHECK(IsInvalid(supply.SetPlace(f.GridPlace())));
    f.indices[4] = 2;
    f.vertices[1] = SupplyVertices;
    CHECK(IsInvalid(supply.SetPlace(f.VertexPlace())));
    f.vertices[1] = 1;
    f.mesh.normals = Span<const Vec3>(f.normals, SupplyVertices - 1);
    CHECK(IsInvalid(supply.SetPlace(f.VertexPlace())));
    f.mesh.normals = f.normals;

    // 라이트맵 UV 채널이 없는 메시는 격자에 놓이지 않는다. 정점 묶음은 마지막 채널을 읽는다.
    f.mesh.lightmapChannel = SupplyChannels;
    CHECK(IsInvalid(supply.SetPlace(f.GridPlace())));
    REQUIRE(supply.SetPlace(f.VertexPlace()).IsOk());
    REQUIRE(f.Call(supply, "LightmapUvs", f.VertexBatch()).IsOk());
    const float lastChannel[] = {0.75f, 0.25f};
    CHECK(f.Matches(1, lastChannel));
    f.mesh.lightmapChannel = 1;

    uint32 many[BakeMaterialLanes + 1] = {};
    BakeSupplyPlace tooMany;
    tooMany.vertices = many;
    CHECK(IsInvalid(supply.SetPlace(tooMany)));
    f.view.gridSide = 0;
    CHECK(IsInvalid(supply.SetPlace(f.VertexPlace())));
}

// 평가기와 이은 시험: signedNormal 재질 공간 모듈의 대표 노멀은 0이 아니고, 빈도 Instance인 격자
// 값은 칸마다 다르다(perLane).
TEST(BakeMaterialSupply_Evaluator) {
    SupplyFixture s;
    BakeMaterialSupply supply(s.table, s.values, s.view);
    REQUIRE(supply.SetPlace(s.GridPlace()).IsOk());
    EvalFixture f;
    f.options.signedNormal = true;
    const IrValueId position = f.Input("PixelPosition", IrFloat(2), IrFrequency::Instance);
    const IrValueId outputs[] = {f.Input("PixelNormal", IrFloat(3), IrFrequency::Pixel), position,
                                 f.Binary(IrOp::Add, position, position)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.evaluator.Evaluate(s.Grid(), supply).IsOk());
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const uint32 quad = (lane / BakeMaterialGridSide / 2) * BakeMaterialQuadSide +
                            (lane % BakeMaterialGridSide) / 2;
        const float x = static_cast<float>(quad * 2 + lane % 2) + 0.5f;
        CHECK(f.Value(0, lane, 0) == 0.0f && f.Value(0, lane, 2) == 1.0f);
        CHECK(f.Value(1, lane) == x);
        CHECK(f.Value(2, lane) == x + x);
    }
}

// 넓은 칸의 나머지 길: 격자 위치 값을 조건으로 쓰는 Branch는 칸마다 다른 쪽을 고르고, 정점 단계의
// 격자 위치 값은 꼭짓점 칸(캔버스 꼭짓점 UV × 한 변)을 거쳐 보간된다.
TEST(BakeMaterialSupply_EvaluatorWideBranchAndInterpolate) {
    SupplyFixture s;
    BakeMaterialSupply supply(s.table, s.values, s.view);
    REQUIRE(supply.SetPlace(s.GridPlace()).IsOk());
    constexpr float SplitX = 10.0f;
    constexpr float Left = 3.0f;
    constexpr float Right = 5.0f;
    EvalFixture f;
    const IrValueId position = f.Input("PixelPosition", IrFloat(2), IrFrequency::Instance);
    const uint8 first[] = {0};
    const IrValueId condition =
        f.Binary(IrOp::GreaterThan, f.Swizzle(position, first), f.Float(SplitX));
    const IrValueId outputs[] = {f.Take(f.builder.Branch(condition, f.Float(Right), f.Float(Left))),
                                 f.Take(f.builder.Interpolate(position))};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.evaluator.Evaluate(s.Grid(), supply).IsOk());

    bool sawLeft = false;
    bool sawRight = false;
    const float side = static_cast<float>(SupplyGridSide);
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const uint32 quad =
            (lane / BakeMaterialGridSide / BakeMaterialQuadLanes) * BakeMaterialQuadSide +
            (lane % BakeMaterialGridSide) / BakeMaterialQuadLanes;
        const float x = static_cast<float>(s.quads[quad].texelX + lane % 2) + 0.5f;
        const bool right = x > SplitX;
        sawLeft = sawLeft || !right;
        sawRight = sawRight || right;
        CHECK(f.Value(0, lane) == (right ? Right : Left));

        const Vec2(&corners)[BakeMaterialCorners] = BakeCanvasUvs[s.quads[quad].triangle];
        const float u = corners[0].x + SupplyB1 * (corners[1].x - corners[0].x) +
                        SupplyB2 * (corners[2].x - corners[0].x);
        const float v = corners[0].y + SupplyB1 * (corners[1].y - corners[0].y) +
                        SupplyB2 * (corners[2].y - corners[0].y);
        CHECK(f.Value(1, lane, 0) == u * side);
        CHECK(f.Value(1, lane, 1) == v * side);
    }

    CHECK(sawLeft && sawRight);
}

} // namespace bake_material_supply_tests_file
