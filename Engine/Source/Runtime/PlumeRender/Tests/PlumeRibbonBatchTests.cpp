#include "PlumeSpriteBatchSupport.h"

#include "../Private/PlumeRibbonVertexUpdate.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <RenderData/RenderRibbonBatch.h>
#include <TestSupport/Test.h>

// PU7e3 Ribbon 묶음 시험이다(Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md
// 10.21.4·10.21.11절): 다시 만들기(입력 조건·평활·tick 표지), 자리 대응 표 전부(이전 넷의 차례가
// layout과 렌더러에서 다름)와 half 열, 이전 열 대체, 기본값, 10.15.9절 설정·나눔 대응, 로컬·월드
// 이미터의 시작·끝 월드 위치, 단면 복사, velocity·castShadow·hitProxy, 건너뛰기, 장면에서 tick
// 번호로만 다시 만들기(일시정지·World pause·null 행).
namespace plume_ribbon_batch_tests_file {

using namespace rocks;
using namespace rocks::plume_sprite_batch_test;

namespace {

constexpr int32 RibbonRows = 3;
constexpr uint32 RibbonFloats = 44;
constexpr uint32 RibbonHalves = 4;
constexpr uint32 Half = render::RenderParticleHalfAttribute;
constexpr uint32 None = render::RenderParticleNoAttribute;
constexpr uint64 RibbonTick = 7;
constexpr uint32 RibbonGroup = 2;
constexpr int32 SpawnPerTick = 4;

// 렌더러 속성(RenderRibbonAttribute 차례)마다 기대 offset과 읽는 layout 자리다(앞에 쓰지 않는 열을
// 두어 layout 열 번호와 묶음 offset이 다르다). 이전 넷은 렌더러 차례가 Width·Twist·Facing이고
// layout 차례는 Width·Facing·Twist다.
struct RibbonTableRow {
    uint32 offset;
    PlumeRibbonLayoutSlot slot;
};

constexpr RibbonTableRow RibbonTable[render::RenderRibbonAttributeCount] = {
    {0, PlumeRibbonLayoutSlot::Position},
    {3, PlumeRibbonLayoutSlot::Velocity},
    {6, PlumeRibbonLayoutSlot::Width},
    {7, PlumeRibbonLayoutSlot::Twist},
    {Half | 0, PlumeRibbonLayoutSlot::Color},
    {8, PlumeRibbonLayoutSlot::Facing},
    {11, PlumeRibbonLayoutSlot::NormalizedAge},
    {12, PlumeRibbonLayoutSlot::MaterialRandom},
    {13, PlumeRibbonLayoutSlot::MaterialParam0},
    {17, PlumeRibbonLayoutSlot::MaterialParam1},
    {21, PlumeRibbonLayoutSlot::MaterialParam2},
    {25, PlumeRibbonLayoutSlot::MaterialParam3},
    {29, PlumeRibbonLayoutSlot::DistanceFromStart},
    {30, PlumeRibbonLayoutSlot::U0Override},
    {31, PlumeRibbonLayoutSlot::V0RangeOverride},
    {33, PlumeRibbonLayoutSlot::U1Override},
    {34, PlumeRibbonLayoutSlot::V1RangeOverride},
    {36, PlumeRibbonLayoutSlot::PrevPosition},
    {39, PlumeRibbonLayoutSlot::PrevRibbonWidth},
    {43, PlumeRibbonLayoutSlot::PrevRibbonTwist},
    {40, PlumeRibbonLayoutSlot::PrevRibbonFacing},
};

// Ribbon 기본 binding 이름의 입자 layout이다(이전 값은 Particles.Previous.X). previous가 거짓이면
// 이전 열을 두지 않는다.
void AddRibbonVariables(PlumeDataSetLayout& layout, bool previous) noexcept {
    const struct {
        StringView name;
        PlumeTypeId type;
    } variables[] = {
        {"Particles.UnusedFloat", PlumeTypes::Float},
        {"Particles.UnusedHalf", PlumeTypes::Half},
        {"Particles.Position", PlumeTypes::Position},
        {"Particles.Color", PlumeTypes::HalfVec4},
        {"Particles.Velocity", PlumeTypes::Vec3},
        {"Particles.RibbonWidth", PlumeTypes::Float},
        {"Particles.RibbonTwist", PlumeTypes::Float},
        {"Particles.RibbonFacing", PlumeTypes::Vec3},
        {"Particles.NormalizedAge", PlumeTypes::Float},
        {"Particles.MaterialRandom", PlumeTypes::Float},
        {"Particles.DynamicMaterialParameter", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter1", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter2", PlumeTypes::Vec4},
        {"Particles.DynamicMaterialParameter3", PlumeTypes::Vec4},
        {"Particles.RibbonUVDistance", PlumeTypes::Float},
        {"Particles.RibbonU0Override", PlumeTypes::Float},
        {"Particles.RibbonV0RangeOverride", PlumeTypes::Vec2},
        {"Particles.RibbonU1Override", PlumeTypes::Float},
        {"Particles.RibbonV1RangeOverride", PlumeTypes::Vec2},
        {"Particles.RibbonLinkOrder", PlumeTypes::Float},
    };
    for (const auto& variable : variables) {
        REQUIRE(layout.AddVariable(variable.name, variable.type));
    }

    if (previous) {
        REQUIRE(layout.AddVariable("Particles.Previous.Position", PlumeTypes::Position));
        REQUIRE(layout.AddVariable("Particles.Previous.RibbonWidth", PlumeTypes::Float));
        REQUIRE(layout.AddVariable("Particles.Previous.RibbonFacing", PlumeTypes::Vec3));
        REQUIRE(layout.AddVariable("Particles.Previous.RibbonTwist", PlumeTypes::Float));
    }
}

// 실행 설정이 복사하는 것과 같은 Ribbon 렌더러 사본이다(PlumeSystemRuntimeData의 RuntimeRibbon과
// 같은 함수로 푼다 — 그리기 설정은 props에서 옮긴다).
struct RibbonBatchRenderer {
    RibbonBatchRenderer() noexcept : ribbon(TestAllocator()) {
    }

    bool Build(const PlumeRibbonRendererProperties& props, const PlumeDataSetLayout& particles,
               bool precise) noexcept {
        PlumeRendererBindingContext context;
        context.sourceEmitterName = SpriteBatchEmitter;
        context.renderDefaults.preciseMotionVectors = precise;
        if (!ribbon.layout.Build(props, particles, context, "Batch.Ribbon")) {
            return false;
        }

        if (!PlumeBuildRibbonShape(props, ribbon.shape)) {
            return false;
        }

        ribbon.tessellation = PlumeMakeRibbonTessellationSettings(props);
        ribbon.generation = PlumeMakeRibbonGenerationConfig(props, ribbon.layout);
        ribbon.uv0 = props.uv0Settings;
        ribbon.uv1 = props.uv1Settings;
        ribbon.draw.facingMode = props.facingMode;
        ribbon.draw.drawDirection = props.drawDirection;
        ribbon.draw.castShadows = props.castShadows;
        ribbon.draw.useGeometryNormals = props.useGeometryNormals;
        ribbon.draw.motionVectorSetting = props.motionVectorSetting;
        return true;
    }

    PlumeRuntimeRibbonRenderer ribbon;
};

// tick한 것처럼 값을 읽은 Ribbon 상태다(묶음 번호 RibbonGroup).
void RibbonBatchState(PlumeRendererState& state) noexcept {
    state.kind = PlumeRendererKind::Ribbon;
    state.hasValues = true;
    state.tickDeltaSeconds = SpriteBatchTickSeconds;
    state.tickedBuild = SpriteBatchBuild;
    state.material.slot = RibbonGroup;
}

// 정점 자료를 만들고 묶음 하나를 계획해 쓴다(계획한 묶음이 없으면 frame.batches가 빈다).
struct RibbonBatchWrite {
    RibbonBatchWrite() noexcept : builder(TestAllocator()), arena(TestAllocator()) {
    }

    bool Run(const RibbonBatchRenderer& renderer, const ParticleBuffer* buffer,
             PlumeRendererState& state, PlumeSpriteBatchInput input, bool localSpace,
             const Vec3& tile) noexcept {
        builder.Clear();
        bool overflow = false;
        return builder.AddRibbon(input, state, renderer.ribbon, buffer, localSpace, tile).IsOk() &&
               builder.Write(arena, frame, overflow).IsOk() && !overflow;
    }

    PlumeParticleFrameBuilder builder;
    FrameArena arena;
    render::RenderParticleFrame frame;
};

} // namespace

// 다시 만들기: 입자 하나·위치 열 없음·잇기 순서 없음이면 자료를 지우고 평활은 그대로, 셋이면 자료를
// 만들고 평활을 갱신한다. null 버퍼도 지운다. tick 표지는 늘 적고, 다른 인스턴스의 표지면 평활과
// 경고 표지를 새로 시작한다.
TEST(PlumeRender_RibbonRegenerate) {
    SpriteBatchColumns one;
    AddRibbonVariables(one.layout, false);
    REQUIRE(one.Fill(1));
    SpriteBatchColumns three;
    AddRibbonVariables(three.layout, false);
    REQUIRE(three.Fill(RibbonRows));
    PlumeRibbonRendererProperties props(TestAllocator());
    RibbonBatchRenderer renderer;
    REQUIRE(renderer.Build(props, three.layout, false));

    PlumeRibbonRendererState state(TestAllocator());
    state.smoothing.angle = 0.5f;
    state.smoothing.totalSegmentLength = 9.0f;
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, one.Buffer(), RibbonTick, "Batch", 0, state));
    CHECK(!state.hasData);
    CHECK(state.generatedTickSerial == RibbonTick);
    CHECK(state.vertexData.sortedIndices.IsEmpty());
    CHECK(state.smoothing.angle == 0.5f);
    CHECK(state.smoothing.totalSegmentLength == 9.0f);

    REQUIRE(
        PlumeRegenerateRibbon(renderer.ribbon, three.Buffer(), RibbonTick + 1, "Batch", 0, state));
    CHECK(state.hasData);
    CHECK(state.generatedTickSerial == RibbonTick + 1);
    CHECK(state.vertexData.sortedIndices.Size() == static_cast<usize>(RibbonRows));
    CHECK(state.vertexData.ribbons.Size() == 1);
    CHECK(state.smoothing.totalSegmentLength > 0.0f);

    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, nullptr, RibbonTick + 2, "Batch", 0, state));
    CHECK(!state.hasData);
    CHECK(state.generatedTickSerial == RibbonTick + 2);
    CHECK(state.vertexData.sortedIndices.IsEmpty());

    // 위치 열이 없거나 잇기 순서가 없으면(잇기 순서 binding·UniqueID 열·NormalizedAge 대체 모두
    // 없음) 입자가 셋이어도 지운다.
    PlumeRibbonRendererProperties noPosition(TestAllocator());
    noPosition.positionBinding.rootName.Clear();
    PlumeRibbonRendererProperties noLink(TestAllocator());
    noLink.ribbonLinkOrderBinding.rootName.Clear();
    noLink.normalizedAgeBinding.rootName.Clear();
    for (const PlumeRibbonRendererProperties* props : {&noPosition, &noLink}) {
        RibbonBatchRenderer missing;
        REQUIRE(missing.Build(*props, three.layout, false));
        REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, three.Buffer(), RibbonTick + 3, "Batch", 0,
                                      state));
        REQUIRE(state.hasData);
        const float smoothed = state.smoothing.totalSegmentLength;
        REQUIRE(PlumeRegenerateRibbon(missing.ribbon, three.Buffer(), RibbonTick + 4, "Batch", 0,
                                      state));
        CHECK(!state.hasData);
        CHECK(state.vertexData.sortedIndices.IsEmpty());
        CHECK(state.smoothing.totalSegmentLength == smoothed);
    }

    // 인스턴스를 다시 만들면(tick 표지 위 32bit가 바뀜) 평활과 경고 표지를 새로 시작한다. 같은
    // 인스턴스의 다음 tick은 평활을 잇는다.
    constexpr uint64 FirstInstance = uint64{1} << 32;
    constexpr uint64 SecondInstance = uint64{2} << 32;
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, three.Buffer(), FirstInstance | 1, "Batch", 0,
                                  state));
    REQUIRE(state.smoothing.totalSegmentLength > 0.0f);
    state.generationErrorReported = true;
    REQUIRE(
        PlumeRegenerateRibbon(renderer.ribbon, one.Buffer(), FirstInstance | 2, "Batch", 0, state));
    CHECK(state.smoothing.totalSegmentLength > 0.0f);
    CHECK(state.generationErrorReported);
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, one.Buffer(), SecondInstance | 1, "Batch", 0,
                                  state));
    CHECK(!state.hasData);
    CHECK(state.generatedTickSerial == (SecondInstance | 1));
    CHECK(state.smoothing.totalSegmentLength == 0.0f);
    CHECK(state.smoothing.angle == 0.0f);
    CHECK(!state.generationErrorReported);
}

// 자리 대응 표 전부: 쓰는 열만 자리 차례로 이어 붙이고(half 열은 halfValues), 이전 넷은 렌더러
// 차례에 맞춰 묶는다. 값은 layout 열과 같다. 설정·배열·리본 위치·단면·묶음 칸도 대응표 그대로다.
TEST(PlumeRender_RibbonBatchTable) {
    SpriteBatchColumns columns;
    AddRibbonVariables(columns.layout, true);
    REQUIRE(columns.Fill(RibbonRows));
    PlumeRibbonRendererProperties props(TestAllocator());
    props.facingMode = PlumeRibbonFacingMode::Custom;
    props.drawDirection = PlumeRibbonDrawDirection::BackToFront;
    props.castShadows = false;
    props.uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::ScaledUniformly;
    props.uv0Settings.scale = Vec2d(2.0, 3.0);
    props.uv0Settings.offset = Vec2d(0.5, 0.25);
    props.uv1Settings.distributionMode =
        PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength;
    RibbonBatchRenderer renderer;
    REQUIRE(renderer.Build(props, columns.layout, true));
    const PlumeRibbonLayout& layout = renderer.ribbon.layout;
    for (uint32 slot = 0; slot < PlumeRibbonLayoutSlotCount; ++slot) {
        REQUIRE(layout.Column(static_cast<PlumeRibbonLayoutSlot>(slot)).Found());
    }

    PlumeRendererState state(TestAllocator());
    RibbonBatchState(state);
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick, "Batch", 0,
                                  state.ribbon));
    REQUIRE(state.ribbon.hasData);
    state.ribbon.smoothing.angle = 0.125f;
    state.ribbon.smoothing.curvature = 4.0f;
    state.ribbon.smoothing.twistAngle = 0.25f;
    state.ribbon.smoothing.twistCurvature = 8.0f;

    const Vec3 tile(1.0f, -2.0f, 0.0f);
    const Vec3d origin(5.0, 6.0, 7.0);
    RibbonBatchWrite write;
    REQUIRE(write.Run(renderer, columns.Buffer(), state,
                      SpriteBatchInput(Span<PlumeRendererState>(&state, 1), origin), false, tile));
    const render::RenderParticleFrame& frame = write.frame;
    REQUIRE(frame.batches.Size() == 1);
    const render::RenderParticleBatch& batch = frame.batches[0];
    CHECK(batch.shape == render::RenderParticleShape::Ribbon);
    CHECK(batch.count == static_cast<uint32>(RibbonRows));
    CHECK(frame.values.Size() == RibbonFloats * RibbonRows);
    CHECK(frame.halfValues.Size() == RibbonHalves * RibbonRows);
    CHECK(frame.intValues.IsEmpty());
    REQUIRE(batch.ribbon != nullptr);
    const render::RenderRibbonBatch& ribbon = *batch.ribbon;

    const ParticleBuffer& buffer = *columns.Buffer();
    for (uint32 attribute = 0; attribute < render::RenderRibbonAttributeCount; ++attribute) {
        const RibbonTableRow& row = RibbonTable[attribute];
        CHECK(ribbon.attributes.offsets[attribute] == row.offset);
        const PlumeRendererColumn& column = layout.Column(row.slot);
        const uint32 components = render::RenderRibbonAttributeComponents(
            static_cast<render::RenderRibbonAttribute>(attribute));
        for (uint32 component = 0; component < components; ++component) {
            for (int32 particle = 0; particle < RibbonRows; ++particle) {
                if ((row.offset & Half) != 0) {
                    CHECK(SpriteBatchHalfAt(frame, batch, row.offset, component, particle) ==
                          buffer.HalfComponent(column.column + component)[particle]);
                } else {
                    CHECK(SpriteBatchFloatAt(frame, batch, row.offset, component, particle) ==
                          buffer.FloatComponent(column.column + component)[particle]);
                }
            }
        }
    }

    // 설정(10.15.9절).
    const render::RenderRibbonSettings& settings = ribbon.settings;
    CHECK(settings.facing == render::RenderRibbonFacing::Custom);
    CHECK(settings.drawDirection == render::RenderRibbonDrawDirection::BackToFront);
    CHECK(!settings.localSpace);
    CHECK(settings.accurateMotion);
    CHECK(settings.geometryNormals);
    CHECK(settings.flipNormalToView == renderer.ribbon.shape.flipNormalToView);
    CHECK(settings.drawBackFaces == renderer.ribbon.shape.disableBackfaceCulling);
    CHECK(settings.dynamicParameterMask == 0xFFFFu);
    const Vec3d worldOrigin = Vec3d(1.0, -2.0, 0.0) * static_cast<double>(PlumeLwcTileSize);
    CHECK(settings.worldOrigin == worldOrigin);
    CHECK(settings.uvs[0].distribution == render::RenderRibbonUvDistribution::ScaledUniformly);
    CHECK(settings.uvs[0].vScale == 3.0f);
    CHECK(settings.uvs[0].vOffset == 0.25f);
    CHECK(settings.uvs[1].distribution ==
          render::RenderRibbonUvDistribution::TiledFromStartOverRibbonLength);

    // 나눔: Automatic, 평활 넷, LOD 거리 덮어쓰기 없음.
    CHECK(ribbon.tessellation.automatic);
    CHECK(!ribbon.tessellation.constantFactor);
    CHECK(ribbon.tessellation.segmentAngle == 0.125f);
    CHECK(ribbon.tessellation.segmentCurvature == 4.0f);
    CHECK(ribbon.tessellation.twistAngle == 0.25f);
    CHECK(ribbon.tessellation.twistCurvature == 8.0f);
    CHECK(ribbon.tessellation.distanceOverride == -1.0f);

    // 위치 기본값은 컴포넌트 원점 − worldOrigin이고 이전 위치 기본값도 같다.
    const Vec3d position = origin - worldOrigin;
    const Vec4 expectedPosition(static_cast<float>(position.x), static_cast<float>(position.y),
                                static_cast<float>(position.z), 0.0f);
    CHECK(
        ribbon.attributes.defaults[static_cast<uint32>(render::RenderRibbonAttribute::Position)] ==
        expectedPosition);
    CHECK(ribbon.attributes
              .defaults[static_cast<uint32>(render::RenderRibbonAttribute::PreviousPosition)] ==
          expectedPosition);

    // 배열은 보관 자료 그대로, 리본 시작·끝은 tile 원점을 더한 월드 위치다.
    const PlumeRibbonVertexData& data = state.ribbon.vertexData;
    REQUIRE(ribbon.sortedIndices.Size() == data.sortedIndices.Size());
    for (usize index = 0; index < data.sortedIndices.Size(); ++index) {
        CHECK(ribbon.sortedIndices[index] == data.sortedIndices[index]);
        CHECK(ribbon.tangentsAndDistances[index] == data.tangentsAndDistances[index]);
    }

    CHECK(ribbon.segments.Size() == data.segments.Size());
    CHECK(ribbon.ribbonIndices.Size() == data.ribbonIndices.Size());
    REQUIRE(ribbon.ribbons.Size() == 1);
    const render::RenderRibbonInfo& info = ribbon.ribbons[0];
    const PlumeRibbonInfo& source = data.ribbons[0];
    CHECK(info.start == source.startPosition + worldOrigin);
    CHECK(info.end == source.endPosition + worldOrigin);
    CHECK(info.firstSegment == source.firstSegment);
    CHECK(info.segmentCount == source.segmentCount);
    CHECK(info.firstIndex == source.firstSorted);
    CHECK(info.lastIndex == source.lastSorted);
    CHECK(info.uScale[0] == source.uv0.scale);
    CHECK(info.uOffset[1] == source.uv1.offset);
    CHECK(info.uDistribution[0] == source.uv0.distributionScaler);

    // 단면은 실행 설정 shape에서 복사한다(쌍은 uint16 둘).
    const PlumeRibbonShape& shape = renderer.ribbon.shape;
    REQUIRE(ribbon.sliceVertices.Size() == shape.sliceVertices.Size());
    REQUIRE(ribbon.slicePairs.Size() * 2 == shape.slicePairs.Size());
    for (usize index = 0; index < shape.sliceVertices.Size(); ++index) {
        CHECK(ribbon.sliceVertices[index].position == shape.sliceVertices[index].position);
        CHECK(ribbon.sliceVertices[index].normal == shape.sliceVertices[index].normal);
        CHECK(ribbon.sliceVertices[index].textureV == shape.sliceVertices[index].textureV);
    }

    for (usize index = 0; index < ribbon.slicePairs.Size(); ++index) {
        CHECK(ribbon.slicePairs[index].first == shape.slicePairs[index * 2]);
        CHECK(ribbon.slicePairs[index].second == shape.slicePairs[index * 2 + 1]);
    }

    // 묶음 칸: 그리기 순서 번호, 그림자·hit proxy·velocity, 정렬·컬링은 기본값.
    CHECK(batch.sortOrderHint == static_cast<int32>(RibbonGroup));
    CHECK(!batch.castShadow);
    CHECK(batch.hitProxy);
    CHECK(batch.velocity);
    CHECK(batch.deltaSeconds == SpriteBatchTickSeconds);
    CHECK(batch.sort.mode == render::RenderParticleSortMode::None);
    CHECK(!batch.cull.distanceCulling);
    CHECK(batch.cull.visibilityTagAttribute == None);
}

// 이전 열 대체: 정밀이고 이전 열이 없으면 이전 넷이 현재 열을 묶는다. 정밀이 아니면 이전 넷을
// 묶지 않고 accurateMotion도 거짓이다. 이전 기본값은 현재 기본값이다.
TEST(PlumeRender_RibbonBatchPreviousFallback) {
    SpriteBatchColumns columns;
    AddRibbonVariables(columns.layout, false);
    REQUIRE(columns.Fill(RibbonRows));
    PlumeRibbonRendererProperties props(TestAllocator());
    props.facingMode = PlumeRibbonFacingMode::CustomSideVector;
    for (const bool precise : {true, false}) {
        RibbonBatchRenderer renderer;
        REQUIRE(renderer.Build(props, columns.layout, precise));
        PlumeRendererState state(TestAllocator());
        RibbonBatchState(state);
        REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick, "Batch", 0,
                                      state.ribbon));
        RibbonBatchWrite write;
        REQUIRE(write.Run(renderer, columns.Buffer(), state,
                          SpriteBatchInput(Span<PlumeRendererState>(&state, 1)), false,
                          Vec3(0.0f, 0.0f, 0.0f)));
        REQUIRE(write.frame.batches.Size() == 1);
        const render::RenderRibbonBatch& ribbon = *write.frame.batches[0].ribbon;
        const render::RenderRibbonAttributes& attributes = ribbon.attributes;
        CHECK(ribbon.settings.accurateMotion == precise);
        CHECK(ribbon.settings.facing == render::RenderRibbonFacing::CustomSideVector);
        const struct {
            render::RenderRibbonAttribute previous;
            render::RenderRibbonAttribute current;
        } pairs[] = {
            {render::RenderRibbonAttribute::PreviousPosition,
             render::RenderRibbonAttribute::Position},
            {render::RenderRibbonAttribute::PreviousWidth, render::RenderRibbonAttribute::Width},
            {render::RenderRibbonAttribute::PreviousTwist, render::RenderRibbonAttribute::Twist},
            {render::RenderRibbonAttribute::PreviousFacing, render::RenderRibbonAttribute::Facing},
        };
        for (const auto& pair : pairs) {
            const uint32 previous = static_cast<uint32>(pair.previous);
            const uint32 current = static_cast<uint32>(pair.current);
            CHECK(attributes.offsets[current] != None);
            CHECK(attributes.offsets[previous] == (precise ? attributes.offsets[current] : None));
            CHECK(attributes.defaults[previous] == attributes.defaults[current]);
        }
    }
}

// 로컬 이미터: 리본 시작·끝은 컴포넌트 변환으로 월드가 되고, 위치 기본값은 원점, worldOrigin은
// 0이다. 단면이 평면이 아니면 geometryNormals는 useGeometryNormals와 상관없이 참이다. motion
// vector를 끄면 velocity가 거짓이다.
TEST(PlumeRender_RibbonBatchLocalSpace) {
    SpriteBatchColumns columns;
    AddRibbonVariables(columns.layout, false);
    REQUIRE(columns.Fill(RibbonRows));
    PlumeRibbonRendererProperties props(TestAllocator());
    props.shape = PlumeRibbonShapeMode::Tube;
    props.useGeometryNormals = false;
    props.motionVectorSetting = PlumeRendererMotionVectorSetting::Disable;
    RibbonBatchRenderer renderer;
    REQUIRE(renderer.Build(props, columns.layout, false));
    PlumeRendererState state(TestAllocator());
    RibbonBatchState(state);
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick, "Batch", 0,
                                  state.ribbon));
    PlumeSpriteBatchInput input =
        SpriteBatchInput(Span<PlumeRendererState>(&state, 1), Vec3d(5.0, 6.0, 7.0));
    input.componentToWorld = Mat4d::Translation(Vec3d(100.0, 200.0, 300.0));
    RibbonBatchWrite write;
    REQUIRE(write.Run(renderer, columns.Buffer(), state, input, true, Vec3(1.0f, 1.0f, 1.0f)));
    REQUIRE(write.frame.batches.Size() == 1);
    const render::RenderRibbonBatch& ribbon = *write.frame.batches[0].ribbon;
    CHECK(ribbon.settings.localSpace);
    CHECK(ribbon.settings.worldOrigin == Vec3d());
    CHECK(ribbon.settings.geometryNormals);
    CHECK(!ribbon.settings.accurateMotion);
    CHECK(!write.frame.batches[0].velocity);
    CHECK(
        ribbon.attributes.defaults[static_cast<uint32>(render::RenderRibbonAttribute::Position)] ==
        Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    REQUIRE(ribbon.ribbons.Size() == 1);
    const PlumeRibbonInfo& source = state.ribbon.vertexData.ribbons[0];
    CHECK(ribbon.ribbons[0].start == source.startPosition + Vec3d(100.0, 200.0, 300.0));
    CHECK(ribbon.ribbons[0].end == source.endPosition + Vec3d(100.0, 200.0, 300.0));
}

// 나눔 대응(10.15.9절): Custom 고정은 상한 max(1, factor)·화면 오차 끔, Custom 자유는 최소 각과
// 화면 오차를 그대로, Disabled는 상한 1이다.
TEST(PlumeRender_RibbonBatchTessellation) {
    SpriteBatchColumns columns;
    AddRibbonVariables(columns.layout, false);
    REQUIRE(columns.Fill(RibbonRows));
    struct Case {
        PlumeRibbonTessellationMode mode;
        int32 factor;
        bool constant;
        bool screenSpace;
        uint32 maxFactor;
        bool expectConstant;
        bool expectScreenSpace;
    };
    const Case cases[] = {
        {PlumeRibbonTessellationMode::Custom, 0, true, true, 1, true, false},
        {PlumeRibbonTessellationMode::Custom, 5, false, true, 5, false, true},
        {PlumeRibbonTessellationMode::Disabled, 5, false, true, 1, false, true},
    };
    for (const Case& value : cases) {
        PlumeRibbonRendererProperties props(TestAllocator());
        props.tessellationMode = value.mode;
        props.tessellationFactor = value.factor;
        props.useConstantFactor = value.constant;
        props.screenSpaceTessellation = value.screenSpace;
        props.tessellationAngle = 30.0f;
        RibbonBatchRenderer renderer;
        REQUIRE(renderer.Build(props, columns.layout, false));
        PlumeRendererState state(TestAllocator());
        RibbonBatchState(state);
        REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick, "Batch", 0,
                                      state.ribbon));
        RibbonBatchWrite write;
        REQUIRE(write.Run(renderer, columns.Buffer(), state,
                          SpriteBatchInput(Span<PlumeRendererState>(&state, 1)), false,
                          Vec3(0.0f, 0.0f, 0.0f)));
        REQUIRE(write.frame.batches.Size() == 1);
        const render::RenderRibbonTessellation& tessellation =
            write.frame.batches[0].ribbon->tessellation;
        CHECK(!tessellation.automatic);
        CHECK(tessellation.maxFactor == value.maxFactor);
        CHECK(tessellation.constantFactor == value.expectConstant);
        if (value.mode == PlumeRibbonTessellationMode::Custom) {
            CHECK(tessellation.screenSpace == value.expectScreenSpace);
            CHECK(tessellation.minAngle == renderer.ribbon.tessellation.minAngleRadians);
        }
    }
}

// 건너뛰기: 첫 tick 전, 입자 버퍼 없음·입자 0, 보관 자료 없음, 빈 sortedIndices면 묶음이 없다.
TEST(PlumeRender_RibbonBatchSkips) {
    SpriteBatchColumns columns;
    AddRibbonVariables(columns.layout, false);
    REQUIRE(columns.Fill(RibbonRows));
    SpriteBatchColumns one;
    AddRibbonVariables(one.layout, false);
    REQUIRE(one.Fill(1));
    PlumeRibbonRendererProperties props(TestAllocator());
    RibbonBatchRenderer renderer;
    REQUIRE(renderer.Build(props, columns.layout, false));
    const Vec3 tile(0.0f, 0.0f, 0.0f);

    PlumeRendererState state(TestAllocator());
    RibbonBatchState(state);
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick, "Batch", 0,
                                  state.ribbon));
    const PlumeSpriteBatchInput input = SpriteBatchInput(Span<PlumeRendererState>(&state, 1));
    RibbonBatchWrite write;
    REQUIRE(write.Run(renderer, columns.Buffer(), state, input, false, tile));
    CHECK(write.frame.batches.Size() == 1);

    state.hasValues = false;
    REQUIRE(write.Run(renderer, columns.Buffer(), state, input, false, tile));
    CHECK(write.frame.batches.IsEmpty());
    state.hasValues = true;

    REQUIRE(write.Run(renderer, nullptr, state, input, false, tile));
    CHECK(write.frame.batches.IsEmpty());

    // 입자 하나면 자료를 지워 그리지 않는다.
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, one.Buffer(), RibbonTick + 1, "Batch", 0,
                                  state.ribbon));
    REQUIRE(write.Run(renderer, one.Buffer(), state, input, false, tile));
    CHECK(write.frame.batches.IsEmpty());

    // 모든 입자가 최소 길이 안이면 순 번호가 빈다.
    REQUIRE(PlumeRegenerateRibbon(renderer.ribbon, columns.Buffer(), RibbonTick + 2, "Batch", 0,
                                  state.ribbon));
    state.ribbon.vertexData.sortedIndices.Clear();
    REQUIRE(write.Run(renderer, columns.Buffer(), state, input, false, tile));
    CHECK(write.frame.batches.IsEmpty());
}

// 장면: Ribbon 정점 자료는 읽은 tick 번호가 바뀔 때만 다시 만든다. 일시정지·World pause 동안은
// 표지가 그대로이고, 그리기 끔은 만들기를 막지 않으며, null 행(숨김)인 동안은 만들지 않으며, 다시
// 보이면 만든다. Ribbon은 더 이상 "아직 그리지 않음" 경고를 내지 않는다.
TEST(PlumeRender_RibbonSceneRegeneratesOnTick) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSceneRig rig;
    rig.source.options.positions = true;
    rig.source.options.spawnInfo = true;
    rig.source.AddUserInt("User.SpawnCount", SpawnPerTick);
    rig.source.AddUserInt("User.SpawnGroup", 0);
    REQUIRE((rig.Begin() && rig.Prime()));
    {
        PlumeRibbonRendererProperties ribbon(TestAllocator());
        // 손 조립 입자는 NormalizedAge가 없어 Age를 잇기 순서로 쓴다.
        REQUIRE(PlumeSetBindingName(ribbon.ribbonLinkOrderBinding, "Particles.Age",
                                    PlumeRendererSourceMode::Particles, SpriteBatchEmitter));
        const PlumeRendererProperties* list[] = {&ribbon};
        PlumeSlotRenderers slots[1];
        slots[0].renderers = list;
        PlumeSystemRuntimeInput input = rig.source.Input();
        input.emitterRenderers = Span<const PlumeSlotRenderers>(slots, 1);
        auto made = MakePlumeSystemRuntimeData(rig.source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        REQUIRE(made.Value()->ribbonRenderers.Size() == 1);
        rig.data = SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
    }

    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->renderers.Size() == 1);
    const PlumeRendererState& state = proxy->renderers[0];
    REQUIRE(state.kind == PlumeRendererKind::Ribbon);
    CHECK(state.ribbon.generatedTickSerial != 0);
    CHECK(state.ribbon.generatedTickSerial == proxy->readTickSerial);
    // 모든 입자가 한 점이라 자료는 있지만 순 번호가 비어 묶음이 없다.
    CHECK(state.ribbon.hasData);
    CHECK(state.ribbon.vertexData.sortedIndices.IsEmpty());
    CHECK(rig.plumeScene->LastBuiltBatchCount() == 0);
    CHECK(logs.Count("Plume {Kind} renderer {Index} of {System}.{Emitter} is not drawn yet") == 0);

    // 일시정지: tick 표지가 그대로라 다시 만들지 않는다.
    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    const uint64 generated = state.ribbon.generatedTickSerial;
    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.plumeScene->FindEffect(component)->renderers[0].ribbon.generatedTickSerial ==
          generated);
    REQUIRE(rig.On(component,
                   [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(false)); }));

    // World pause도 같다. 풀면 다음 tick 표지로 다시 만든다.
    rig.world->SetPaused(true);
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.plumeScene->FindEffect(component)->renderers[0].ribbon.generatedTickSerial ==
          generated);
    rig.world->SetPaused(false);
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    CHECK(proxy->renderers[0].ribbon.generatedTickSerial != generated);
    CHECK(proxy->renderers[0].ribbon.generatedTickSerial == instance->TickSerial());

    // 그리기 끔(건너뛰기 2)은 만들기를 막지 않는다: 끈 동안 tick하면 그 tick으로 만들고, 일시정지한
    // 뒤 다시 켜도 같은 tick 자료다(PUD460).
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRenderingEnabled(false));
    }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    const uint64 disabledTick = instance->TickSerial();
    CHECK(proxy->renderers[0].ribbon.generatedTickSerial == disabledTick);
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetPaused(true));
        CHECK(effect.SetRenderingEnabled(true));
    }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.plumeScene->FindEffect(component)->renderers[0].ribbon.generatedTickSerial ==
          disabledTick);
    REQUIRE(rig.On(component,
                   [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(false)); }));

    // 숨김: 행이 null이라 tick해도 만들지 않는다. 다시 보이면 만든다.
    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { effect.SetHiddenInGame(true); }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->primitive.IsNull());
    instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    for (const PlumeRendererState& hidden : proxy->renderers) {
        CHECK(hidden.ribbon.generatedTickSerial != instance->TickSerial());
    }

    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { effect.SetHiddenInGame(false); }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(!proxy->primitive.IsNull());
    REQUIRE(proxy->renderers.Size() == 1);
    instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    CHECK(proxy->renderers[0].ribbon.generatedTickSerial == instance->TickSerial());
}

} // namespace plume_ribbon_batch_tests_file
