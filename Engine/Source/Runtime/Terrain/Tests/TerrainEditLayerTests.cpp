// edit layer 클래스 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 5.2절 TN2a 세부): 능력 질의 일곱·
// alpha 지원·범위·값·기본 이름·높이 섞기 방식을 UE 값(LandscapeEditLayer.h:112–183·389–461,
// LandscapeEditLayer.cpp:15–18·48–104·204–207·419–429)과 대조하고 Validate 경계를 본다. 필드를 쓰는
// 시험은 에디터 데이터 빌드만이다(필드가 UE처럼 에디터 전용).
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.h>
#include <Terrain/EditLayers/TerrainProceduralLayer.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/EditLayers/TerrainStandardLayer.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_edit_layer_tests_file {

namespace {

constexpr TerrainToolTargetType AllTargetTypes[] = {TerrainToolTargetType::Heightmap,
                                                    TerrainToolTargetType::Weightmap,
                                                    TerrainToolTargetType::Visibility};

#if ROCKS_WITH_EDITOR_DATA
float EditLayerNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}
#endif

// 절차 기반이 정하는 값만 보려고 하위 클래스가 정할 질의를 채운 시험용 절차 layer다.
class ProbeProceduralLayer final : public TerrainProceduralLayer {
public:
    explicit ProbeProceduralLayer(Allocator& allocator) noexcept
        : TerrainProceduralLayer(allocator) {
    }

    bool SupportsTargetType(TerrainToolTargetType type) const noexcept override {
        return type == TerrainToolTargetType::Heightmap;
    }

    bool NeedsPersistentTextures() const noexcept override {
        return false;
    }

    bool SupportsMultiple() const noexcept override {
        return true;
    }

    StringView DefaultName() const noexcept override {
        return "Probe";
    }
};

// 한 layer의 능력 일곱이 기대 값인지다.
struct Capabilities {
    bool persistent;
    bool editingTools;
    bool multiple;
    bool beingCollapsedAway;
    bool collapsingTo;
    bool scriptBrushes;
};

bool HasCapabilities(const TerrainEditLayer& layer, const Capabilities& expected) noexcept {
    return layer.NeedsPersistentTextures() == expected.persistent &&
           layer.SupportsEditingTools() == expected.editingTools &&
           layer.SupportsMultiple() == expected.multiple &&
           layer.SupportsBeingCollapsedAway() == expected.beingCollapsedAway &&
           layer.SupportsCollapsingTo() == expected.collapsingTo &&
           layer.SupportsScriptBrushes() == expected.scriptBrushes;
}

#if ROCKS_WITH_EDITOR_DATA
// 오름차순 대표 에셋 참조 하나를 더한다.
bool AddSubtractive(TerrainEditLayer& layer, Allocator& allocator, uint64 low,
                    StringView path = StringView()) noexcept {
    SoftObjectRef<TerrainLayerInfo> entry(allocator);
    if (!entry.TryAssign(AssetId{Guid{0, low}}, path)) {
        return false;
    }

    return layer.subtractiveLayers.TryPushBack(Move(entry)).IsOk();
}
#endif

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// 기본 필드는 UE 선언 값이다(LandscapeEditLayer.h:344–360 — guid는 만드는 조작이 넣는다).
TEST(Terrain_EditLayerDefaults) {
    SystemAllocator allocator;
    const TerrainStandardLayer layer(allocator);
    CHECK(layer.guid == Guid{});
    CHECK(layer.name == Name());
    CHECK(layer.visible && !layer.locked);
    CHECK(layer.heightAlpha == 1.0f && layer.weightAlpha == 1.0f);
    CHECK(layer.subtractiveLayers.IsEmpty());
    CHECK(layer.Validate());
}
#endif

// 표준 layer: 모든 능력 참, 기본 이름 "Layer", Additive, 높이·weight alpha 지원.
TEST(Terrain_EditLayerStandardCapabilitiesMatchUe) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    for (TerrainToolTargetType type : AllTargetTypes) {
        CHECK(layer.SupportsTargetType(type));
    }

    CHECK(HasCapabilities(layer, Capabilities{true, true, true, true, true, true}));
    CHECK(layer.DefaultName() == "Layer");
    CHECK(layer.HeightBlendMode() == TerrainHeightBlendMode::Additive);
    CHECK(layer.SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap));
    CHECK(layer.SupportsAlphaForTargetType(TerrainToolTargetType::Weightmap));
    CHECK(!layer.SupportsAlphaForTargetType(TerrainToolTargetType::Visibility));
}

// 패치 layer: 대상 셋 모두와 여럿만 참, 데이터를 저장하지 않음, AlphaBlend, 높이·weight alpha 지원.
TEST(Terrain_EditLayerPatchCapabilitiesMatchUe) {
    SystemAllocator allocator;
    TerrainPatchLayer layer(allocator);
    for (TerrainToolTargetType type : AllTargetTypes) {
        CHECK(layer.SupportsTargetType(type));
    }

    CHECK(HasCapabilities(layer, Capabilities{false, false, true, false, false, false}));
    CHECK(layer.DefaultName() == "Patches");
    CHECK(layer.HeightBlendMode() == TerrainHeightBlendMode::AlphaBlend);
    CHECK(layer.SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap));
    CHECK(layer.SupportsAlphaForTargetType(TerrainToolTargetType::Weightmap));
    CHECK(!layer.SupportsAlphaForTargetType(TerrainToolTargetType::Visibility));
}

// spline layer: 도구 편집·여럿·위 합침 받기·스크립트 brush 거짓, alpha 없음(늘 1),
// LegacyAlphaBlend, 기본 이름 "Splines".
TEST(Terrain_EditLayerSplineCapabilitiesMatchUe) {
    SystemAllocator allocator;
    TerrainSplineLayer layer(allocator);
    for (TerrainToolTargetType type : AllTargetTypes) {
        CHECK(layer.SupportsTargetType(type));
        CHECK(!layer.SupportsAlphaForTargetType(type));
    }

    CHECK(HasCapabilities(layer, Capabilities{true, false, false, false, true, false}));
    CHECK(layer.DefaultName() == "Splines");
    CHECK(layer.HeightBlendMode() == TerrainHeightBlendMode::LegacyAlphaBlend);
}

#if ROCKS_WITH_EDITOR_DATA
// alpha 값: 표준은 높이·weight 필드, Visibility는 1. spline은 필드와 상관없이 늘 1(UE 재정의).
TEST(Terrain_EditLayerAlphaForTargetTypeMatchesUe) {
    SystemAllocator allocator;
    TerrainStandardLayer standard(allocator);
    standard.heightAlpha = -0.5f;
    standard.weightAlpha = 0.25f;
    CHECK(standard.AlphaForTargetType(TerrainToolTargetType::Heightmap) == -0.5f);
    CHECK(standard.AlphaForTargetType(TerrainToolTargetType::Weightmap) == 0.25f);
    CHECK(standard.AlphaForTargetType(TerrainToolTargetType::Visibility) == 1.0f);

    TerrainSplineLayer spline(allocator);
    spline.heightAlpha = 0.5f;
    spline.weightAlpha = 0.5f;
    for (TerrainToolTargetType type : AllTargetTypes) {
        CHECK(spline.AlphaForTargetType(type) == 1.0f);
    }
}
#endif

// 절차 기반: 도구 편집·위 합침 받기·아래로 합치기·스크립트 brush 거짓, 섞기 Additive(기반 값 —
// alpha 섞기 절차 layer는 TN15가 재정의한다), alpha 지원은 기반 값.
TEST(Terrain_EditLayerProceduralCapabilitiesMatchUe) {
    SystemAllocator allocator;
    const ProbeProceduralLayer layer(allocator);
    CHECK(!layer.SupportsEditingTools());
    CHECK(!layer.SupportsBeingCollapsedAway());
    CHECK(!layer.SupportsCollapsingTo());
    CHECK(!layer.SupportsScriptBrushes());
    CHECK(layer.HeightBlendMode() == TerrainHeightBlendMode::Additive);
    CHECK(layer.SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap));
}

// alpha 범위: 높이 [−1, 1], 그 밖 [0, 1](UE GetAlphaRangeForTargetType의 default 포함).
TEST(Terrain_EditLayerAlphaRangeMatchesUe) {
    const Interval<float> height = TerrainEditLayer::AlphaRange(TerrainToolTargetType::Heightmap);
    const Interval<float> weight = TerrainEditLayer::AlphaRange(TerrainToolTargetType::Weightmap);
    const Interval<float> hole = TerrainEditLayer::AlphaRange(TerrainToolTargetType::Visibility);
    CHECK(height.min == -1.0f && height.max == 1.0f);
    CHECK(weight.min == 0.0f && weight.max == 1.0f);
    CHECK(hole.min == 0.0f && hole.max == 1.0f);
}

#if ROCKS_WITH_EDITOR_DATA
// Validate: alpha는 범위 안의 유한 값, 빼기 목록은 null 없는 대표 에셋 참조의 오름차순·중복 없음.
TEST(Terrain_EditLayerValidateBounds) {
    SystemAllocator allocator;
    TerrainStandardLayer layer(allocator);
    const auto rejected = [&]() noexcept {
        auto valid = layer.Validate();
        return !valid && valid.Error() == ErrorCode::InvalidArgument;
    };

    const float heightInside[] = {-1.0f, 0.0f, 1.0f};
    const float heightOutside[] = {-1.0001f, 1.0001f, EditLayerNaN()};
    for (float value : heightInside) {
        layer.heightAlpha = value;
        CHECK(layer.Validate());
    }

    for (float value : heightOutside) {
        layer.heightAlpha = value;
        CHECK(rejected());
    }

    layer.heightAlpha = 1.0f;
    const float weightInside[] = {0.0f, 0.5f, 1.0f};
    const float weightOutside[] = {-0.0001f, 1.0001f, EditLayerNaN()};
    for (float value : weightInside) {
        layer.weightAlpha = value;
        CHECK(layer.Validate());
    }

    for (float value : weightOutside) {
        layer.weightAlpha = value;
        CHECK(rejected());
    }

    layer.weightAlpha = 1.0f;
    REQUIRE(AddSubtractive(layer, allocator, 2));
    REQUIRE(AddSubtractive(layer, allocator, 5));
    CHECK(layer.Validate());
    // 중복.
    REQUIRE(AddSubtractive(layer, allocator, 5));
    CHECK(rejected());
    CHECK(layer.subtractiveLayers.TryPopBack());
    // 내림차순.
    REQUIRE(AddSubtractive(layer, allocator, 3));
    CHECK(rejected());
    CHECK(layer.subtractiveLayers.TryPopBack());
    // 하위 객체 경로가 있는 참조.
    REQUIRE(AddSubtractive(layer, allocator, 9, "Inner"));
    CHECK(rejected());
    CHECK(layer.subtractiveLayers.TryPopBack());
    // null 참조.
    REQUIRE(layer.subtractiveLayers.TryPushBack(SoftObjectRef<TerrainLayerInfo>(allocator)));
    CHECK(rejected());
    CHECK(layer.subtractiveLayers.TryPopBack());
    CHECK(layer.Validate());
}
#endif

#if ROCKS_WITH_EDITOR_DATA
namespace {

// TerrainEditLayer 필드 id다(없으면 0 id — 시험이 null이 아님을 먼저 본다).
Guid EditLayerFieldId(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<TerrainEditLayer>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

bool EditLayerCanEdit(const TerrainEditLayer& layer, Guid field, EditOrigin origin) noexcept {
    return layer.CanEdit(EditQuery{field, PropertyPath{}, origin});
}

constexpr EditOrigin EditLayerSourcedOrigins[] = {EditOrigin::User};
constexpr EditOrigin EditLayerPassingOrigins[] = {EditOrigin::Tool, EditOrigin::Propagation,
                                                  EditOrigin::Undo};

} // namespace

// 잠금 hook(UE ULandscapeEditLayerBase::CanEditChange): locked는 늘 열림, 잠긴 layer의 다른 필드는
// User에 닫힘, alpha는 그 대상 종류를 지원할 때만(spline은 닫힘). 도구·복사·undo 출처는 늘 열림.
// spline alpha도 User만 닫힌다(조작 함수는 AlphaUnsupported 거부로 막는다).
TEST(Terrain_EditLayerCanEditMatchesUe) {
    SystemAllocator allocator;
    const Guid lockedField = EditLayerFieldId("locked");
    const Guid visibleField = EditLayerFieldId("visible");
    const Guid heightAlphaField = EditLayerFieldId("heightAlpha");
    const Guid weightAlphaField = EditLayerFieldId("weightAlpha");
    const Guid nameField = EditLayerFieldId("name");
    const Guid subtractiveField = EditLayerFieldId("subtractiveLayers");
    REQUIRE(lockedField != Guid{} && visibleField != Guid{});
    REQUIRE(heightAlphaField != Guid{} && weightAlphaField != Guid{});
    REQUIRE(nameField != Guid{} && subtractiveField != Guid{});
    const Guid everyField[] = {lockedField,      visibleField, heightAlphaField,
                               weightAlphaField, nameField,    subtractiveField};

    TerrainStandardLayer standard(allocator);
    for (const EditOrigin origin : EditLayerSourcedOrigins) {
        for (const Guid field : everyField) {
            CHECK(EditLayerCanEdit(standard, field, origin));
        }
    }

    standard.locked = true;
    for (const EditOrigin origin : EditLayerSourcedOrigins) {
        CHECK(EditLayerCanEdit(standard, lockedField, origin));
        CHECK(!EditLayerCanEdit(standard, visibleField, origin));
        CHECK(!EditLayerCanEdit(standard, heightAlphaField, origin));
        CHECK(!EditLayerCanEdit(standard, weightAlphaField, origin));
        CHECK(!EditLayerCanEdit(standard, nameField, origin));
        CHECK(!EditLayerCanEdit(standard, subtractiveField, origin));
    }

    for (const EditOrigin origin : EditLayerPassingOrigins) {
        for (const Guid field : everyField) {
            CHECK(EditLayerCanEdit(standard, field, origin));
        }
    }

    TerrainSplineLayer spline(allocator);
    for (const EditOrigin origin : EditLayerSourcedOrigins) {
        CHECK(EditLayerCanEdit(spline, visibleField, origin));
        CHECK(!EditLayerCanEdit(spline, heightAlphaField, origin));
        CHECK(!EditLayerCanEdit(spline, weightAlphaField, origin));
    }

    for (const EditOrigin origin : EditLayerPassingOrigins) {
        CHECK(EditLayerCanEdit(spline, heightAlphaField, origin));
        CHECK(EditLayerCanEdit(spline, weightAlphaField, origin));
    }
}
#endif

} // namespace rocks::test::terrain_edit_layer_tests_file
