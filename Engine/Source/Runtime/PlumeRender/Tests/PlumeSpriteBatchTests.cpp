#include "PlumeSpriteBatchSupport.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLimits.h>
#include <TestSupport/Test.h>

#include <string.h>

// PU6c3 Sprite 묶음 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.5·
// 10.18.9절): 자리 대응 표 전체(25자리 + CustomSorting + tag)와 half 열, 이전 열 대체, Automatic
// 풀이 넷, pixel coverage 표, 기본값·binding 덮기·dynamic parameter bit·이전 기본값, 건너뛰기,
// deltaSeconds, 값 복사 golden과 결정성.
namespace plume_sprite_batch_tests_file {

using namespace rocks;
using namespace rocks::plume_sprite_batch_test;

namespace {

constexpr int32 TableRows = 3;
constexpr uint32 TableFloats = 56;
constexpr uint32 TableHalves = 6;
constexpr uint32 TableCustomOffset = 36;
constexpr uint32 Half = render::RenderParticleHalfAttribute;
constexpr uint32 None = render::RenderParticleNoAttribute;
constexpr uint32 TagValue = 2;
constexpr int32 FrontHint = 5;

// 렌더러 속성(RenderSpriteAttribute 차례)마다 기대 offset과 읽는 layout 자리다(앞에 쓰지 않는
// float·half·int 열을 하나씩 두어 layout 열 번호와 묶음 offset이 다르다). fallback은 이전 자리에
// 열이 없을 때 읽는 현재 자리다(이전 자리가 아니면 slot과 같다).
struct TableRow {
    uint32 offset;
    PlumeSpriteLayoutSlot slot;
    PlumeSpriteLayoutSlot fallback;
};

constexpr TableRow Table[render::RenderSpriteAttributeCount] = {
    {0, PlumeSpriteLayoutSlot::Position, PlumeSpriteLayoutSlot::Position},
    {3, PlumeSpriteLayoutSlot::Velocity, PlumeSpriteLayoutSlot::Velocity},
    {6, PlumeSpriteLayoutSlot::Rotation, PlumeSpriteLayoutSlot::Rotation},
    {7, PlumeSpriteLayoutSlot::Size, PlumeSpriteLayoutSlot::Size},
    {Half | 0, PlumeSpriteLayoutSlot::Color, PlumeSpriteLayoutSlot::Color},
    {9, PlumeSpriteLayoutSlot::Facing, PlumeSpriteLayoutSlot::Facing},
    {12, PlumeSpriteLayoutSlot::Alignment, PlumeSpriteLayoutSlot::Alignment},
    {15, PlumeSpriteLayoutSlot::SubImage, PlumeSpriteLayoutSlot::SubImage},
    {32, PlumeSpriteLayoutSlot::CameraOffset, PlumeSpriteLayoutSlot::CameraOffset},
    {Half | 4, PlumeSpriteLayoutSlot::UvScale, PlumeSpriteLayoutSlot::UvScale},
    {33, PlumeSpriteLayoutSlot::PivotOffset, PlumeSpriteLayoutSlot::PivotOffset},
    {37, PlumeSpriteLayoutSlot::NormalizedAge, PlumeSpriteLayoutSlot::NormalizedAge},
    {35, PlumeSpriteLayoutSlot::MaterialRandom, PlumeSpriteLayoutSlot::MaterialRandom},
    {16, PlumeSpriteLayoutSlot::MaterialParam0, PlumeSpriteLayoutSlot::MaterialParam0},
    {20, PlumeSpriteLayoutSlot::MaterialParam1, PlumeSpriteLayoutSlot::MaterialParam1},
    {24, PlumeSpriteLayoutSlot::MaterialParam2, PlumeSpriteLayoutSlot::MaterialParam2},
    {28, PlumeSpriteLayoutSlot::MaterialParam3, PlumeSpriteLayoutSlot::MaterialParam3},
    {38, PlumeSpriteLayoutSlot::PrevPosition, PlumeSpriteLayoutSlot::Position},
    {41, PlumeSpriteLayoutSlot::PrevVelocity, PlumeSpriteLayoutSlot::Velocity},
    {44, PlumeSpriteLayoutSlot::PrevRotation, PlumeSpriteLayoutSlot::Rotation},
    {45, PlumeSpriteLayoutSlot::PrevSize, PlumeSpriteLayoutSlot::Size},
    {47, PlumeSpriteLayoutSlot::PrevFacing, PlumeSpriteLayoutSlot::Facing},
    {50, PlumeSpriteLayoutSlot::PrevAlignment, PlumeSpriteLayoutSlot::Alignment},
    {53, PlumeSpriteLayoutSlot::PrevCameraOffset, PlumeSpriteLayoutSlot::CameraOffset},
    {54, PlumeSpriteLayoutSlot::PrevPivotOffset, PlumeSpriteLayoutSlot::PivotOffset},
};

// 자리 대응 표의 입자 layout이다(Sprite 기본 binding 이름 — 이전 값은 Particles.Previous.X).
void AddTableVariables(PlumeDataSetLayout& layout) noexcept {
    const struct {
        StringView name;
        PlumeTypeId type;
    } variables[] = {
        {"Particles.UnusedFloat", PlumeTypes::Float},
        {"Particles.UnusedHalf", PlumeTypes::Half},
        {"Particles.UnusedInt", PlumeTypes::Int},
        {"Particles.Position", PlumeTypes::Position},
        {"Particles.Color", PlumeTypes::HalfVec4},
        {"Particles.Velocity", PlumeTypes::Vec3},
        {"Particles.SpriteRotation", PlumeTypes::Float},
        {"Particles.SpriteSize", PlumeTypes::Vec2},
        {"Particles.SpriteFacing", PlumeTypes::Vec3},
        {"Particles.SpriteAlignment", PlumeTypes::Vec3},
        {"Particles.SubImageIndex", PlumeTypes::Float},
        {"Particles.DynamicMaterialParameter", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter1", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter2", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter3", PlumeTypes::Vec4},
        {"Particles.CameraOffset", PlumeTypes::Float},
        {"Particles.UVScale", PlumeTypes::HalfVec2},
        {"Particles.PivotOffset", PlumeTypes::Vec2},
        {"Particles.MaterialRandom", PlumeTypes::Float},
        {"Particles.Age", PlumeTypes::Float},
        {"Particles.NormalizedAge", PlumeTypes::Float},
        {"Particles.Previous.Position", PlumeTypes::Position},
        {"Particles.Previous.Velocity", PlumeTypes::Vec3},
        {"Particles.Previous.SpriteRotation", PlumeTypes::Float},
        {"Particles.Previous.SpriteSize", PlumeTypes::Vec2},
        {"Particles.Previous.SpriteFacing", PlumeTypes::Vec3},
        {"Particles.Previous.SpriteAlignment", PlumeTypes::Vec3},
        {"Particles.Previous.CameraOffset", PlumeTypes::Float},
        {"Particles.Previous.PivotOffset", PlumeTypes::Vec2},
        {"Particles.VisibilityTag", PlumeTypes::Int},
    };
    for (const auto& variable : variables) {
        REQUIRE(layout.AddVariable(variable.name, variable.type));
    }
}

// 묶음의 속성마다 값이 그 layout 열과 같은가.
void CheckCopied(const render::RenderParticleFrame& frame, const render::RenderParticleBatch& batch,
                 const PlumeSpriteLayout& layout, const ParticleBuffer& buffer) noexcept {
    for (uint32 attribute = 0; attribute < render::RenderSpriteAttributeCount; ++attribute) {
        const uint32 offset = batch.attributes.offsets[attribute];
        if (offset == None) {
            continue;
        }

        const PlumeRendererColumn& own = layout.Column(Table[attribute].slot);
        const PlumeRendererColumn& column =
            own.Found() ? own : layout.Column(Table[attribute].fallback);
        REQUIRE(column.Found());
        const uint32 components = render::RenderSpriteAttributeComponents(
            static_cast<render::RenderSpriteAttribute>(attribute));
        for (uint32 component = 0; component < components; ++component) {
            for (int32 row = 0; row < static_cast<int32>(batch.count); ++row) {
                if ((offset & Half) != 0) {
                    CHECK(SpriteBatchHalfAt(frame, batch, offset, component, row) ==
                          buffer.HalfComponent(column.column + component)[row]);
                } else {
                    CHECK(SpriteBatchFloatAt(frame, batch, offset, component, row) ==
                          buffer.FloatComponent(column.column + component)[row]);
                }
            }
        }
    }
}

} // namespace

// 자리 대응 표 전체: 25속성 offset(쓰는 열만 자리 차례로), half 열은 half 배열, CustomSorting은
// 정렬 속성, tag는 int 배열 0번, 값은 layout 열 그대로다.
TEST(PlumeRender_SpriteBatchSlotTable) {
    SpriteBatchColumns columns;
    AddTableVariables(columns.layout);
    REQUIRE(columns.Fill(TableRows));
    PlumeSpriteRendererProperties props(TestAllocator());
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* sprite = data.Add(props, columns.layout, true);
    REQUIRE(sprite != nullptr);
    REQUIRE(sprite->layout.PreciseMotionVectors());
    REQUIRE(sprite->layout.ParameterBindings().IsEmpty());
    REQUIRE(sprite->layout.VisibilityTagColumn() == 1);
    sprite->settings.rendererVisibility = TagValue;
    sprite->settings.sortMode = PlumeSortMode::CustomAscending;
    PlumeRendererState state(TestAllocator());
    REQUIRE(SpriteBatchState(*sprite, 0, state));

    PlumeParticleFrameBuilder builder(TestAllocator());
    const PlumeSpriteBatchInput input = SpriteBatchInput(Span<PlumeRendererState>(&state, 1));
    REQUIRE(builder.AddRenderer(input, state, *sprite, columns.Buffer(), false, Vec3()));
    REQUIRE(builder.PlannedCount() == 1);
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow));
    CHECK(!overflow);
    REQUIRE(frame.batches.Size() == 1);
    const render::RenderParticleBatch& batch = frame.batches[0];
    CHECK(frame.values.Size() == TableFloats * TableRows);
    CHECK(frame.halfValues.Size() == TableHalves * TableRows);
    CHECK(frame.intValues.Size() == static_cast<usize>(TableRows));
    CHECK(batch.object == input.object);
    CHECK(batch.shape == render::RenderParticleShape::Sprite);
    CHECK(batch.count == static_cast<uint32>(TableRows));
    CHECK((batch.floatStride == batch.count && batch.halfStride == batch.count &&
           batch.intStride == batch.count));
    CHECK((batch.firstValue == 0 && batch.firstHalf == 0 && batch.firstInt == 0));
    for (uint32 attribute = 0; attribute < render::RenderSpriteAttributeCount; ++attribute) {
        CHECK(batch.attributes.offsets[attribute] == Table[attribute].offset);
    }

    CHECK(batch.sort.mode == render::RenderParticleSortMode::CustomAscending);
    CHECK(batch.sort.customAttribute == TableCustomOffset);
    for (int32 row = 0; row < TableRows; ++row) {
        const PlumeRendererColumn& age =
            sprite->layout.Column(PlumeSpriteLayoutSlot::CustomSorting);
        CHECK(SpriteBatchFloatAt(frame, batch, TableCustomOffset, 0, row) ==
              columns.Buffer()->FloatComponent(age.column)[row]);
        CHECK(frame.intValues[static_cast<usize>(row)] == SpriteBatchInt(1, row));
    }

    CHECK(batch.cull.visibilityTagAttribute == 0);
    CHECK(batch.cull.visibilityTag == static_cast<int32>(TagValue));
    CheckCopied(frame, batch, sprite->layout, *columns.Buffer());
    CHECK(batch.sprite.accurateMotion);
    // 입자 열이 있는 자리의 dynamic parameter bit는 layout mask다.
    CHECK(batch.sprite.dynamicParameterMask == 0xFFFFu);
}

// 이전 열 대체: 정밀이면 이전 열이 없는 이전 자리는 현재 열을 읽고(현재 열도 없으면 없음), 정밀이
// 아니면 이전 열은 복사하지 않는다. half CustomSorting은 half bit를 가지고, custom 정렬이 아니면
// 복사하지 않는다(UE RendererLayoutWithCustomSort).
TEST(PlumeRender_SpriteBatchPreviousFallback) {
    SpriteBatchColumns columns;
    REQUIRE(columns.layout.AddVariable("Particles.Position", PlumeTypes::Position));
    REQUIRE(columns.layout.AddVariable("Particles.Velocity", PlumeTypes::Vec3));
    REQUIRE(columns.layout.AddVariable("Particles.Age", PlumeTypes::Half));
    REQUIRE(columns.layout.AddVariable("Particles.Previous.Position", PlumeTypes::Position));
    REQUIRE(columns.Fill(2));
    PlumeSpriteRendererProperties props(TestAllocator());
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* precise = data.Add(props, columns.layout, true);
    REQUIRE(precise != nullptr);
    precise->settings.sortMode = PlumeSortMode::CustomDescending;
    PlumeRuntimeSpriteRenderer* approximate = data.Add(props, columns.layout, false);
    REQUIRE(approximate != nullptr);
    REQUIRE(approximate->settings.sortMode == PlumeSortMode::None);
    PlumeRendererState states[2] = {PlumeRendererState(TestAllocator()),
                                    PlumeRendererState(TestAllocator())};
    REQUIRE(SpriteBatchState(*precise, 0, states[0]));
    REQUIRE(SpriteBatchState(*approximate, 1, states[1]));

    PlumeParticleFrameBuilder builder(TestAllocator());
    const PlumeSpriteBatchInput input = SpriteBatchInput(Span<PlumeRendererState>(states, 2));
    REQUIRE(builder.AddRenderer(input, states[0], *precise, columns.Buffer(), false, Vec3()));
    REQUIRE(builder.AddRenderer(input, states[1], *approximate, columns.Buffer(), false, Vec3()));
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow));
    REQUIRE(frame.batches.Size() == 2);
    const auto offset = [](const render::RenderParticleBatch& batch,
                           render::RenderSpriteAttribute attribute) noexcept {
        return batch.attributes.offsets[static_cast<uint32>(attribute)];
    };

    // 정밀: Position 0–2, Velocity 3–5, PrevPosition 6–8(제 열), PrevVelocity는 Velocity 열.
    const render::RenderParticleBatch& first = frame.batches[0];
    CHECK(offset(first, render::RenderSpriteAttribute::PreviousPosition) == 6);
    CHECK(offset(first, render::RenderSpriteAttribute::PreviousVelocity) == 3);
    CHECK(offset(first, render::RenderSpriteAttribute::PreviousSize) == None);
    CHECK(offset(first, render::RenderSpriteAttribute::Size) == None);
    CHECK(first.sort.customAttribute == (Half | 0));
    CHECK(first.sprite.accurateMotion);
    CheckCopied(frame, first, precise->layout, *columns.Buffer());

    // 정밀 아님·정렬 없음: 이전 자리와 CustomSorting은 비고 값은 현재 열만(9 + half 1 → 6 float).
    const render::RenderParticleBatch& second = frame.batches[1];
    CHECK(second.firstValue == 9 * 2);
    CHECK(second.firstHalf == 2);
    CHECK(offset(second, render::RenderSpriteAttribute::PreviousPosition) == None);
    CHECK(offset(second, render::RenderSpriteAttribute::PreviousVelocity) == None);
    CHECK(!second.sprite.accurateMotion);
    CHECK(second.sort.customAttribute == None);
    CHECK(frame.values.Size() == (9 + 6) * 2);
    CHECK(frame.halfValues.Size() == 2);
    CheckCopied(frame, second, approximate->layout, *columns.Buffer());
}

// Automatic 풀이 넷: Particles 소스는 열이 있으면 Custom, Emitter 소스는 매개변수 binding이 있으면
// Custom이다(없으면 Unaligned·FaceCamera). 정한 값은 그대로다.
TEST(PlumeRender_SpriteBatchAutomatic) {
    PlumeDataSetLayout bound;
    REQUIRE(bound.AddVariable("Particles.SpriteAlignment", PlumeTypes::Vec3));
    REQUIRE(bound.AddVariable("Particles.SpriteFacing", PlumeTypes::HalfVec3));
    PlumeDataSetLayout empty;
    PlumeSpriteRendererProperties particles(TestAllocator());
    PlumeSpriteRendererProperties emitter(TestAllocator());
    emitter.sourceMode = PlumeRendererSourceMode::Emitter;
    PlumeSpriteRendererProperties cleared(TestAllocator());
    cleared.sourceMode = PlumeRendererSourceMode::Emitter;
    cleared.spriteAlignmentBinding.rootName.Clear();
    cleared.spriteFacingBinding.rootName.Clear();
    SpriteBatchData data;
    REQUIRE(data.Add(particles, bound, false) != nullptr);
    REQUIRE(data.Add(particles, empty, false) != nullptr);
    REQUIRE(data.Add(emitter, empty, false) != nullptr);
    REQUIRE(data.Add(cleared, empty, false) != nullptr);
    PlumeRuntimeSpriteRenderer* fixed = data.Add(particles, bound, false);
    REQUIRE(fixed != nullptr);
    fixed->settings.alignment = PlumeSpriteAlignment::VelocityAligned;
    fixed->settings.facing = PlumeSpriteFacing::FaceCameraDistanceBlend;

    Array<PlumeRendererState> states(TestAllocator());
    REQUIRE(PlumeBuildRendererStates(data.data, true, states));
    REQUIRE(states.Size() == 5);
    const struct {
        render::RenderSpriteAlignment alignment;
        render::RenderSpriteFacing facing;
    } expected[] = {
        {render::RenderSpriteAlignment::CustomAlignment,
         render::RenderSpriteFacing::CustomFacingVector},
        {render::RenderSpriteAlignment::Unaligned, render::RenderSpriteFacing::FaceCamera},
        {render::RenderSpriteAlignment::CustomAlignment,
         render::RenderSpriteFacing::CustomFacingVector},
        {render::RenderSpriteAlignment::Unaligned, render::RenderSpriteFacing::FaceCamera},
        {render::RenderSpriteAlignment::VelocityAligned,
         render::RenderSpriteFacing::FaceCameraDistanceBlend},
    };
    for (usize index = 0; index < states.Size(); ++index) {
        CHECK(states[index].index == static_cast<uint32>(index));
        CHECK(states[index].sprite.alignment == expected[index].alignment);
        CHECK(states[index].sprite.facing == expected[index].facing);
        CHECK(!states[index].hasValues);
    }
}

// PU7e1b: 렌더러 상태는 그리기 순서 차례로 서고(Mesh가 Sprite보다 앞인 시스템도), 종류와 종류 목록
// 안 번호를 가진다. 행 자원 묶음 번호는 상태 번호다(PU7e2). 아직 그리지 않는 종류(Mesh)는
// 렌더러마다 경고 한 줄이고 Sprite·Ribbon은 경고하지 않는다(10.21.2절).
TEST(PlumeRender_SpriteBatchStatesDrawOrder) {
    constexpr const char* UndrawnWarning =
        "Plume {Kind} renderer {Index} of {System}.{Emitter} is not drawn yet";
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeDataSetLayout empty;
    PlumeSpriteRendererProperties particles(TestAllocator());
    SpriteBatchData data;
    REQUIRE(data.Add(particles, empty, false) != nullptr);
    REQUIRE(data.Add(particles, empty, false) != nullptr);
    REQUIRE(data.data.ribbonRenderers.TryEmplaceBack(TestAllocator()));
    REQUIRE(data.data.meshRenderers.TryEmplaceBack(TestAllocator()));
    // 그리기 순서: Mesh 0, Sprite 1, Ribbon 0, Sprite 0.
    PlumeRendererDrawSlot mesh;
    mesh.kind = PlumeRendererKind::Mesh;
    mesh.renderer = 2;
    PlumeRendererDrawSlot ribbon;
    ribbon.kind = PlumeRendererKind::Ribbon;
    ribbon.renderer = 3;
    Array<PlumeRendererDrawSlot>& order = data.data.rendererDrawOrder;
    REQUIRE(order.Size() == 2);
    const PlumeRendererDrawSlot first = order[0];
    const PlumeRendererDrawSlot second = order[1];
    order.Clear();
    REQUIRE(order.TryPushBack(mesh));
    REQUIRE(order.TryPushBack(second));
    REQUIRE(order.TryPushBack(ribbon));
    REQUIRE(order.TryPushBack(first));

    Array<PlumeRendererState> states(TestAllocator());
    REQUIRE(PlumeBuildRendererStates(data.data, true, states));
    REQUIRE(states.Size() == 4);
    CHECK(states[0].kind == PlumeRendererKind::Mesh);
    CHECK(states[0].material.slot == 0);
    CHECK(states[1].kind == PlumeRendererKind::Sprite);
    CHECK(states[1].index == 1);
    CHECK(states[1].material.slot == 1);
    CHECK(states[2].kind == PlumeRendererKind::Ribbon);
    CHECK(states[2].index == 0);
    CHECK(states[2].material.slot == 2);
    // 새 상태의 Ribbon 몫은 비어 있다(평활 0 — UE render state 다시 만들기와 같은 자리).
    CHECK(!states[2].ribbon.hasData);
    CHECK(states[2].ribbon.generatedTickSerial == 0);
    CHECK(states[2].ribbon.smoothing.totalSegmentLength == 0.0f);
    CHECK(states[2].ribbon.smoothing.angle == 0.0f);
    CHECK(states[3].kind == PlumeRendererKind::Sprite);
    CHECK(states[3].index == 0);
    CHECK(states[3].material.slot == 3);

    PlumeWarnUndrawnRenderers(data.data);
    CHECK(logs.Count(UndrawnWarning) == 1);
}

// pixel coverage: 모드마다 켜짐·색 비율(Enabled는 0), Automatic은 머티리얼 blend로(없으면 끔),
// 상태 만들기는 프로젝트 기본값이 꺼졌으면 Automatic을 Disabled로, 비율은 0–1로 자른다.
TEST(PlumeRender_SpriteBatchPixelCoverage) {
    constexpr float Blend = 0.5f;
    const BlendMode translucent = BlendMode::Translucent;
    const BlendMode colored = BlendMode::TranslucentColoredTransmittance;
    const BlendMode additive = BlendMode::Additive;
    const BlendMode opaque = BlendMode::Opaque;
    const struct {
        PlumePixelCoverageMode mode;
        const BlendMode* material;
        bool enabled;
        Vec4 blend;
    } table[] = {
        {PlumePixelCoverageMode::Disabled, &translucent, false, Vec4()},
        {PlumePixelCoverageMode::Enabled, nullptr, true, Vec4()},
        {PlumePixelCoverageMode::EnabledRgba, nullptr, true, Vec4(Blend, Blend, Blend, Blend)},
        {PlumePixelCoverageMode::EnabledRgb, nullptr, true, Vec4(Blend, Blend, Blend, 0.0f)},
        {PlumePixelCoverageMode::EnabledA, nullptr, true, Vec4(0.0f, 0.0f, 0.0f, Blend)},
        {PlumePixelCoverageMode::Automatic, &translucent, true, Vec4(0.0f, 0.0f, 0.0f, Blend)},
        // 반투명 전용에 ColoredTransmittance를 넣는다(PUD436).
        {PlumePixelCoverageMode::Automatic, &colored, true, Vec4(0.0f, 0.0f, 0.0f, Blend)},
        {PlumePixelCoverageMode::Automatic, &additive, true, Vec4(Blend, Blend, Blend, Blend)},
        {PlumePixelCoverageMode::Automatic, &opaque, false, Vec4()},
        {PlumePixelCoverageMode::Automatic, nullptr, false, Vec4()},
    };
    for (const auto& row : table) {
        bool enabled = !row.enabled;
        Vec4 blend(9.0f, 9.0f, 9.0f, 9.0f);
        PlumeResolveSpritePixelCoverage(row.mode, Blend, row.material, enabled, blend);
        CHECK(enabled == row.enabled);
        CHECK(blend == row.blend);
    }

    PlumeDataSetLayout empty;
    PlumeSpriteRendererProperties props(TestAllocator());
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* automatic = data.Add(props, empty, false);
    REQUIRE(automatic != nullptr);
    automatic->settings.pixelCoverageBlend = 2.0f;
    PlumeRuntimeSpriteRenderer* rgb = data.Add(props, empty, false);
    REQUIRE(rgb != nullptr);
    rgb->settings.pixelCoverageMode = PlumePixelCoverageMode::EnabledRgb;
    rgb->settings.pixelCoverageBlend = -1.0f;
    Array<PlumeRendererState> states(TestAllocator());
    REQUIRE(PlumeBuildRendererStates(data.data, true, states));
    CHECK(states[0].sprite.pixelCoverage == PlumePixelCoverageMode::Automatic);
    CHECK(states[0].sprite.pixelCoverageBlend == 1.0f);
    CHECK(states[1].sprite.pixelCoverage == PlumePixelCoverageMode::EnabledRgb);
    CHECK(states[1].sprite.pixelCoverageBlend == 0.0f);
    REQUIRE(PlumeBuildRendererStates(data.data, false, states));
    CHECK(states[0].sprite.pixelCoverage == PlumePixelCoverageMode::Disabled);
    CHECK(states[1].sprite.pixelCoverage == PlumePixelCoverageMode::EnabledRgb);
}

// Emitter 소스 기본값: 입자 하나·값 복사 없음, binding Value는 기본값, Zero는 0, Default는 자리
// 기본값(위치는 컴포넌트 원점 − LWC tile), 이전 기본값은 현재 기본값, dynamic parameter bit는
// binding마다, pivot, 그리기 설정이 묶음으로 간다.
TEST(PlumeRender_SpriteBatchDefaults) {
    SpriteBatchColumns columns;
    REQUIRE(columns.layout.AddVariable("Particles.Age", PlumeTypes::Float));
    REQUIRE(columns.Fill(0));
    PlumeDataSetLayout empty;
    PlumeSpriteRendererProperties props(TestAllocator());
    props.sourceMode = PlumeRendererSourceMode::Emitter;
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* sprite = data.Add(props, empty, false);
    REQUIRE(sprite != nullptr);
    REQUIRE(sprite->layout.ParameterBindings().Size() == PlumeSpriteLayoutDefaultSlotCount);
    PlumeSpriteDrawSettings& settings = sprite->settings;
    settings.pivotInUvSpace = Vec2d(0.25, 0.75);
    settings.castShadows = false;
    settings.includeInHitProxy = false;
    settings.motionVectorSetting = PlumeRendererMotionVectorSetting::Disable;
    settings.enableCameraDistanceCulling = true;
    settings.minCameraDistance = 5.0f;
    settings.maxCameraDistance = 50.0f;
    settings.sortMode = PlumeSortMode::ViewDistance;
    settings.sortOnlyWhenTranslucent = false;
    settings.subImagesX = 2;
    settings.subImagesY = 3;
    settings.subImageBlend = false;
    settings.removeHmdRollInVr = true;
    settings.macroUvRadius = 7.0f;
    settings.minFacingCameraBlendDistance = 1.0f;
    settings.maxFacingCameraBlendDistance = 2.0f;
    settings.cutoutVertexCount = 4;
    for (int32 index = 0; index < 4 * 6; ++index) {
        REQUIRE(
            settings.cutoutVertices.TryPushBack(Vec2(0.0625f * static_cast<float>(index), 1.0f)));
    }

    sprite->drawOrder = FrontHint;
    PlumeRendererState state(TestAllocator());
    REQUIRE(SpriteBatchState(*sprite, 0, state));
    state.sprite.pixelCoverage = PlumePixelCoverageMode::EnabledA;
    state.sprite.pixelCoverageBlend = 0.5f;
    state.sprite.alignment = render::RenderSpriteAlignment::CustomAlignment;
    state.sprite.facing = render::RenderSpriteFacing::FaceCameraPlane;
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::Size,
                                PlumeRendererParameterState::Value, Vec4(3.0f, 4.0f, 0.0f, 0.0f)));
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::Color,
                                PlumeRendererParameterState::Zero));
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::Velocity,
                                PlumeRendererParameterState::Value, Vec4(1.0f, 2.0f, 3.0f, 0.0f)));
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::MaterialParam1,
                                PlumeRendererParameterState::Value, Vec4(5.0f, 6.0f, 7.0f, 8.0f)));

    // world 공간: 위치 기본값은 원점 − tile × tile 크기(Position binding은 Default).
    const Vec3d origin(static_cast<double>(PlumeLwcTileSize) + 5.5, 6.0, -7.0);
    PlumeParticleFrameBuilder builder(TestAllocator());
    const PlumeSpriteBatchInput input =
        SpriteBatchInput(Span<PlumeRendererState>(&state, 1), origin);
    // Emitter 소스는 입자 0개 버퍼에서도 하나를 그린다.
    REQUIRE(builder.AddRenderer(input, state, *sprite, columns.Buffer(), false,
                                Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(
        builder.AddRenderer(input, state, *sprite, columns.Buffer(), true, Vec3(1.0f, 0.0f, 0.0f)));
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow));
    REQUIRE(frame.batches.Size() == 2);
    CHECK(frame.values.IsEmpty());
    CHECK((frame.halfValues.IsEmpty() && frame.intValues.IsEmpty()));
    const render::RenderSpriteAttributes slotDefaults;
    const auto defaultOf = [](const render::RenderParticleBatch& batch,
                              render::RenderSpriteAttribute attribute) noexcept {
        return batch.attributes.defaults[static_cast<uint32>(attribute)];
    };

    const render::RenderParticleBatch& world = frame.batches[0];
    CHECK(world.count == 1);
    for (uint32 attribute = 0; attribute < render::RenderSpriteAttributeCount; ++attribute) {
        CHECK(world.attributes.offsets[attribute] == None);
    }

    CHECK(defaultOf(world, render::RenderSpriteAttribute::Position) ==
          Vec4(5.5f, 6.0f, -7.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::PreviousPosition) ==
          Vec4(5.5f, 6.0f, -7.0f, 0.0f));
    CHECK(world.sprite.worldOrigin == Vec3d(static_cast<double>(PlumeLwcTileSize), 0.0, 0.0));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::Size) == Vec4(3.0f, 4.0f, 0.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::PreviousSize) ==
          Vec4(3.0f, 4.0f, 0.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::Color) == Vec4());
    CHECK(defaultOf(world, render::RenderSpriteAttribute::Velocity) ==
          Vec4(1.0f, 2.0f, 3.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::PreviousVelocity) ==
          Vec4(1.0f, 2.0f, 3.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::DynamicParameter1) ==
          Vec4(5.0f, 6.0f, 7.0f, 8.0f));
    // Default 상태는 자리 기본값 그대로다(UV 배율 1, dynamic parameter 0은 1).
    CHECK(defaultOf(world, render::RenderSpriteAttribute::UvScale) ==
          slotDefaults.defaults[static_cast<uint32>(render::RenderSpriteAttribute::UvScale)]);
    CHECK(defaultOf(world, render::RenderSpriteAttribute::DynamicParameter0) ==
          slotDefaults
              .defaults[static_cast<uint32>(render::RenderSpriteAttribute::DynamicParameter0)]);
    // pivot binding이 Default면 pivotInUvSpace다(이전 pivot도).
    CHECK(defaultOf(world, render::RenderSpriteAttribute::Pivot) == Vec4(0.25f, 0.75f, 0.0f, 0.0f));
    CHECK(defaultOf(world, render::RenderSpriteAttribute::PreviousPivot) ==
          Vec4(0.25f, 0.75f, 0.0f, 0.0f));
    // Emitter 소스는 dynamic parameter 넷이 모두 binding이다.
    CHECK(world.sprite.dynamicParameterMask == 0xFFFFu);
    CHECK(world.deltaSeconds == SpriteBatchTickSeconds);
    CHECK(world.sortOrderHint == FrontHint);
    CHECK((!world.castShadow && !world.hitProxy && !world.velocity));
    CHECK(world.sort.mode == render::RenderParticleSortMode::ViewDistance);
    CHECK(!world.sort.onlyWhenTranslucent);
    CHECK(world.sort.customAttribute == None);
    CHECK(world.cull.visibilityTagAttribute == None);
    CHECK(world.cull.distanceCulling);
    CHECK((world.cull.minDistance == 5.0f && world.cull.maxDistance == 50.0f));
    CHECK(world.sprite.alignment == render::RenderSpriteAlignment::CustomAlignment);
    CHECK(world.sprite.facing == render::RenderSpriteFacing::FaceCameraPlane);
    CHECK(!world.sprite.localSpace);
    CHECK(!world.sprite.accurateMotion);
    CHECK(!world.sprite.subImageBlend);
    CHECK(world.sprite.pixelCoverage);
    CHECK(world.sprite.pixelCoverageColorBlend == Vec4(0.0f, 0.0f, 0.0f, 0.5f));
    CHECK(world.sprite.removeHmdRoll);
    CHECK(world.sprite.subImageSize == Vec2(2.0f, 3.0f));
    CHECK((world.sprite.minFacingBlendDistance == 1.0f &&
           world.sprite.maxFacingBlendDistance == 2.0f));
    CHECK(world.sprite.macroUvRadius == 7.0f);
    CHECK(world.sprite.cutoutVertexCount == 4);
    REQUIRE(world.sprite.cutoutVertices.Size() == settings.cutoutVertices.Size());
    CHECK(world.sprite.cutoutVertices.Data() != settings.cutoutVertices.Data());
    CHECK(world.sprite.cutoutVertices[23] == settings.cutoutVertices[23]);

    // local 공간: 위치 기본값은 자리 기본값, worldOrigin은 0이다.
    const render::RenderParticleBatch& local = frame.batches[1];
    CHECK(local.sprite.localSpace);
    CHECK(defaultOf(local, render::RenderSpriteAttribute::Position) ==
          slotDefaults.defaults[static_cast<uint32>(render::RenderSpriteAttribute::Position)]);
    CHECK(local.sprite.worldOrigin == Vec3d());
}

// Particles 소스의 입자가 아닌 binding: User 값이 기본값이 되고 그 dynamic parameter bit만 켠다.
TEST(PlumeRender_SpriteBatchParticleBindings) {
    SpriteBatchColumns columns;
    REQUIRE(columns.layout.AddVariable("Particles.Position", PlumeTypes::Position));
    REQUIRE(columns.layout.AddVariable("Particles.DynamicMaterialParameter", PlumeTypes::Vec4));
    REQUIRE(columns.Fill(1));
    PlumeSpriteRendererProperties props(TestAllocator());
    REQUIRE(PlumeSetBindingName(props.dynamicMaterial2Binding, "User.Tint",
                                PlumeRendererSourceMode::Particles, SpriteBatchEmitter));
    REQUIRE(PlumeSetBindingName(props.positionBinding, "User.Where",
                                PlumeRendererSourceMode::Particles, SpriteBatchEmitter));
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* sprite = data.Add(props, columns.layout, false);
    REQUIRE(sprite != nullptr);
    REQUIRE(sprite->layout.ParameterBindings().Size() == 2);
    PlumeRendererState state(TestAllocator());
    REQUIRE(SpriteBatchState(*sprite, 0, state));
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::MaterialParam2,
                                PlumeRendererParameterState::Value, Vec4(1.0f, 2.0f, 3.0f, 4.0f)));
    REQUIRE(SpriteBatchSetValue(*sprite, state, PlumeSpriteLayoutSlot::Position,
                                PlumeRendererParameterState::Value, Vec4(8.0f, 9.0f, 10.0f, 0.0f)));
    PlumeParticleFrameBuilder builder(TestAllocator());
    const PlumeSpriteBatchInput input =
        SpriteBatchInput(Span<PlumeRendererState>(&state, 1), Vec3d(100.0, 0.0, 0.0));
    REQUIRE(builder.AddRenderer(input, state, *sprite, columns.Buffer(), false, Vec3()));
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow));
    REQUIRE(frame.batches.Size() == 1);
    const render::RenderParticleBatch& batch = frame.batches[0];
    CHECK(batch.sprite.dynamicParameterMask == 0x0F0Fu);
    CHECK(batch.attributes
              .defaults[static_cast<uint32>(render::RenderSpriteAttribute::DynamicParameter2)] ==
          Vec4(1.0f, 2.0f, 3.0f, 4.0f));
    // binding 값이 원점 기본값을 덮는다(열이 없는 위치 자리).
    CHECK(batch.attributes.offsets[static_cast<uint32>(render::RenderSpriteAttribute::Position)] ==
          None);
    CHECK(batch.attributes.defaults[static_cast<uint32>(render::RenderSpriteAttribute::Position)] ==
          Vec4(8.0f, 9.0f, 10.0f, 0.0f));
    CHECK(batch.attributes
              .offsets[static_cast<uint32>(render::RenderSpriteAttribute::DynamicParameter0)] == 0);
}

// 건너뛰기: 첫 tick 전, enabled 값 거짓, 버퍼 없음, Particles 소스 입자 0, 입자가 아닌 보이기 tag가
// rendererVisibility와 다름. tick하지 않은 프레임의 deltaSeconds는 0이다.
TEST(PlumeRender_SpriteBatchSkips) {
    HandOptions options;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties particles(TestAllocator());
    PlumeSpriteRendererProperties emitter(TestAllocator());
    emitter.sourceMode = PlumeRendererSourceMode::Emitter;
    emitter.rendererVisibility = TagValue;
    REQUIRE(PlumeSetBindingName(emitter.enabledBinding, "User.Visible",
                                PlumeRendererSourceMode::Emitter, SpriteBatchEmitter));
    REQUIRE(PlumeSetBindingName(emitter.rendererVisibilityTagBinding, "User.State",
                                PlumeRendererSourceMode::Emitter, SpriteBatchEmitter));
    const PlumeRendererProperties* list[] = {&particles, &emitter};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = list;
    PlumeSystemRuntimeInput runtimeInput = source.Input();
    runtimeInput.emitterRenderers = Span<const PlumeSlotRenderers>(slots, 1);
    runtimeInput.renderDefaults.preciseMotionVectors = false;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), runtimeInput, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.spriteRenderers.Size() == 2);
    const PlumeRuntimeSpriteRenderer& onParticles = data.spriteRenderers[0];
    const PlumeRuntimeSpriteRenderer& onEmitter = data.spriteRenderers[1];
    REQUIRE((onEmitter.enabled.Count() == 1 && onEmitter.visibilityTag.Count() == 1));
    Array<PlumeRendererState> states(TestAllocator());
    REQUIRE(PlumeBuildRendererStates(data, true, states));
    REQUIRE(states.Size() == 2);
    SpriteBatchColumns none;
    REQUIRE(none.layout.AddVariable("Particles.Age", PlumeTypes::Float));
    REQUIRE(none.Fill(0));
    SpriteBatchColumns some;
    REQUIRE(some.layout.AddVariable("Particles.Age", PlumeTypes::Float));
    REQUIRE(some.Fill(2));

    PlumeParticleFrameBuilder builder(TestAllocator());
    const PlumeSpriteBatchInput input = SpriteBatchInput(states.View());
    const auto planned = [&](PlumeRendererState& state, const PlumeRuntimeSpriteRenderer& sprite,
                             const ParticleBuffer* buffer) noexcept {
        builder.Clear();
        CHECK(builder.AddRenderer(input, state, sprite, buffer, false, Vec3()));
        return builder.PlannedCount();
    };

    // 4. 첫 tick 전.
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 0);
    for (PlumeRendererState& state : states) {
        state.hasValues = true;
        state.tickedBuild = SpriteBatchBuild - 1;
        state.tickDeltaSeconds = SpriteBatchTickSeconds;
    }

    // 5. enabled 값 거짓(참이면 낸다).
    states[1].visibilityTagValue.integer = static_cast<int32>(TagValue);
    states[1].enabledValue.integer = 0;
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 0);
    states[1].enabledValue.integer = 1;
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 1);
    // 7. 버퍼 없음(두 소스), Particles 소스 입자 0(Emitter 소스는 하나를 그린다).
    CHECK(planned(states[1], onEmitter, nullptr) == 0);
    CHECK(planned(states[0], onParticles, nullptr) == 0);
    CHECK(planned(states[0], onParticles, none.Buffer()) == 0);
    CHECK(planned(states[1], onEmitter, none.Buffer()) == 1);
    // 8. 보이기 tag 값이 다르다.
    states[1].visibilityTagValue.integer = static_cast<int32>(TagValue) + 1;
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 0);
    states[1].visibilityTagValue.integer = static_cast<int32>(TagValue);
    // binding이 없는 렌더러는 enabled·tag 값을 보지 않는다.
    states[0].enabledValue.integer = 0;
    states[0].visibilityTagValue.integer = 9;
    CHECK(onParticles.enabled.Count() == 0);
    CHECK(planned(states[0], onParticles, some.Buffer()) == 1);

    // 지난 build 뒤 tick하지 않았으면(tickedBuild ≠ buildSerial) deltaSeconds는 0이다.
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 1);
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow));
    REQUIRE(frame.batches.Size() == 1);
    CHECK(frame.batches[0].deltaSeconds == 0.0f);
    states[1].tickedBuild = SpriteBatchBuild;
    CHECK(planned(states[1], onEmitter, some.Buffer()) == 1);
    REQUIRE(builder.Write(arena, frame, overflow));
    CHECK(frame.batches[0].deltaSeconds == SpriteBatchTickSeconds);
}

// 프레임 상한(작은 limit로 본다): 원소 수가 limit와 같으면 모두 남고, 넘게 만드는 묶음부터 뺀다.
// 알림 표지는 처음 넘칠 때 켜지고 그 뒤로 그대로이며, 첫 묶음부터 넘치면 out은 빈 Span이다.
TEST(PlumeRender_SpriteBatchFrameLimit) {
    SpriteBatchColumns columns;
    REQUIRE(columns.layout.AddVariable("Particles.Position", PlumeTypes::Position));
    REQUIRE(columns.layout.AddVariable("Particles.VisibilityTag", PlumeTypes::Int));
    REQUIRE(columns.Fill(2));
    PlumeSpriteRendererProperties props(TestAllocator());
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* sprite = data.Add(props, columns.layout, false);
    REQUIRE(sprite != nullptr);
    PlumeRendererState state(TestAllocator());
    REQUIRE(SpriteBatchState(*sprite, 0, state));
    const PlumeSpriteBatchInput input = SpriteBatchInput(Span<PlumeRendererState>(&state, 1));
    PlumeParticleFrameBuilder builder(TestAllocator());
    for (int32 copy = 0; copy < 3; ++copy) {
        REQUIRE(builder.AddRenderer(input, state, *sprite, columns.Buffer(), false, Vec3()));
    }

    // 묶음마다 float 3 × 2 = 6, int 2다.
    FrameArena arena(TestAllocator());
    render::RenderParticleFrame frame;
    bool overflow = false;
    REQUIRE(builder.Write(arena, frame, overflow, 18));
    CHECK(frame.batches.Size() == 3);
    CHECK(frame.values.Size() == 18);
    CHECK(frame.intValues.Size() == 6);
    CHECK(!overflow);

    REQUIRE(builder.Write(arena, frame, overflow, 17));
    CHECK(frame.batches.Size() == 2);
    CHECK(frame.values.Size() == 12);
    CHECK(frame.intValues.Size() == 4);
    CHECK(overflow);

    REQUIRE(builder.Write(arena, frame, overflow, 6));
    CHECK(frame.batches.Size() == 1);
    CHECK(overflow);

    REQUIRE(builder.Write(arena, frame, overflow, 5));
    CHECK(frame.batches.IsEmpty());
    CHECK(frame.values.IsEmpty());
    CHECK(frame.intValues.IsEmpty());
    CHECK(overflow);
}

// 값 복사 golden(작은 시스템 — 묶음 둘의 first·stride·값)과 결정성(두 번 쓰면 같은 byte).
TEST(PlumeRender_SpriteBatchGolden) {
    SpriteBatchColumns columns;
    REQUIRE(columns.layout.AddVariable("Particles.Position", PlumeTypes::Position));
    REQUIRE(columns.layout.AddVariable("Particles.SpriteSize", PlumeTypes::HalfVec2));
    REQUIRE(columns.layout.AddVariable("Particles.VisibilityTag", PlumeTypes::Int));
    REQUIRE(columns.Fill(2));
    PlumeSpriteRendererProperties props(TestAllocator());
    SpriteBatchData data;
    PlumeRuntimeSpriteRenderer* first = data.Add(props, columns.layout, false);
    PlumeRuntimeSpriteRenderer* second = data.Add(props, columns.layout, false);
    REQUIRE((first != nullptr && second != nullptr));
    PlumeRendererState states[2] = {PlumeRendererState(TestAllocator()),
                                    PlumeRendererState(TestAllocator())};
    REQUIRE(SpriteBatchState(*first, 0, states[0]));
    REQUIRE(SpriteBatchState(*second, 1, states[1]));
    const PlumeSpriteBatchInput input = SpriteBatchInput(Span<PlumeRendererState>(states, 2));
    FrameArena arenas[2] = {FrameArena(TestAllocator()), FrameArena(TestAllocator())};
    render::RenderParticleFrame frames[2];
    for (usize pass = 0; pass < 2; ++pass) {
        PlumeParticleFrameBuilder builder(TestAllocator());
        REQUIRE(builder.AddRenderer(input, states[0], *first, columns.Buffer(), false, Vec3()));
        REQUIRE(builder.AddRenderer(input, states[1], *second, columns.Buffer(), false, Vec3()));
        bool overflow = false;
        REQUIRE(builder.Write(arenas[pass], frames[pass], overflow));
    }

    const render::RenderParticleFrame& frame = frames[0];
    // 입자 둘 × position 셋: x0 x1 y0 y1 z0 z1(열 0–2), 묶음마다 반복.
    const float expectedValues[] = {
        SpriteBatchFloat(0, 0), SpriteBatchFloat(0, 1), SpriteBatchFloat(1, 0),
        SpriteBatchFloat(1, 1), SpriteBatchFloat(2, 0), SpriteBatchFloat(2, 1),
        SpriteBatchFloat(0, 0), SpriteBatchFloat(0, 1), SpriteBatchFloat(1, 0),
        SpriteBatchFloat(1, 1), SpriteBatchFloat(2, 0), SpriteBatchFloat(2, 1),
    };
    const uint16 expectedHalves[] = {
        SpriteBatchHalf(0, 0), SpriteBatchHalf(0, 1), SpriteBatchHalf(1, 0), SpriteBatchHalf(1, 1),
        SpriteBatchHalf(0, 0), SpriteBatchHalf(0, 1), SpriteBatchHalf(1, 0), SpriteBatchHalf(1, 1),
    };
    const int32 expectedInts[] = {SpriteBatchInt(0, 0), SpriteBatchInt(0, 1), SpriteBatchInt(0, 0),
                                  SpriteBatchInt(0, 1)};
    REQUIRE(frame.values.Size() == sizeof(expectedValues) / sizeof(float));
    REQUIRE(frame.halfValues.Size() == sizeof(expectedHalves) / sizeof(uint16));
    REQUIRE(frame.intValues.Size() == sizeof(expectedInts) / sizeof(int32));
    CHECK(memcmp(frame.values.Data(), expectedValues, sizeof(expectedValues)) == 0);
    CHECK(memcmp(frame.halfValues.Data(), expectedHalves, sizeof(expectedHalves)) == 0);
    CHECK(memcmp(frame.intValues.Data(), expectedInts, sizeof(expectedInts)) == 0);
    REQUIRE(frame.batches.Size() == 2);
    CHECK((frame.batches[0].firstValue == 0 && frame.batches[1].firstValue == 6));
    CHECK((frame.batches[0].firstHalf == 0 && frame.batches[1].firstHalf == 4));
    CHECK((frame.batches[0].firstInt == 0 && frame.batches[1].firstInt == 2));
    CHECK(frame.batches[1].floatStride == 2);
    CHECK(frame.batches[1]
              .attributes.offsets[static_cast<uint32>(render::RenderSpriteAttribute::Size)] ==
          (Half | 0));

    // 결정성: 두 번째 쓰기와 값·offset·기본값 byte가 같다.
    const render::RenderParticleFrame& again = frames[1];
    REQUIRE(again.batches.Size() == frame.batches.Size());
    CHECK(memcmp(again.values.Data(), frame.values.Data(), sizeof(expectedValues)) == 0);
    CHECK(memcmp(again.halfValues.Data(), frame.halfValues.Data(), sizeof(expectedHalves)) == 0);
    CHECK(memcmp(again.intValues.Data(), frame.intValues.Data(), sizeof(expectedInts)) == 0);
    for (usize index = 0; index < frame.batches.Size(); ++index) {
        const render::RenderParticleBatch& a = frame.batches[index];
        const render::RenderParticleBatch& b = again.batches[index];
        CHECK(memcmp(a.attributes.offsets, b.attributes.offsets, sizeof(a.attributes.offsets)) ==
              0);
        CHECK(memcmp(a.attributes.defaults, b.attributes.defaults, sizeof(a.attributes.defaults)) ==
              0);
        CHECK((a.firstValue == b.firstValue && a.firstHalf == b.firstHalf &&
               a.firstInt == b.firstInt && a.count == b.count));
    }
}

} // namespace plume_sprite_batch_tests_file
