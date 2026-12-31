#include "../../../../Shaders/Shared/ParticleRibbonRecordLayout.h"
#include "RendererTestMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderRibbonBatch.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/ParticleRibbonTessellation.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <TestSupport/Test.h>

// ribbon 입자 그리기의 시험이다(Docs/Design/Renderer 53.13b절 FU13b): 묶음 검사, 레코드와 표 배치,
// 구간 목록과 나눔 수, 투명 리본의 순서.
using namespace rocks;

namespace particle_ribbon_draw_tests_file {

using render::ParticleDrawSettings;
using render::ParticleIdentityIndices;
using render::ParticleIndexRange;
using render::ParticleSortView;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMaterialId;
using render::RenderParticleBatch;
using render::RenderParticleFrame;
using render::RenderParticleShape;
using render::RenderRibbonAttribute;
using render::RenderRibbonBatch;
using render::RenderRibbonDrawDirection;
using render::RenderRibbonInfo;
using render::RenderRibbonSlicePair;
using render::RenderRibbonSliceVertex;
using render::RenderRibbonTessellation;
using render::RibbonTessellationFactor;
using render::SceneChangeList;

constexpr render::RenderSceneId Scene{6, 1, 0};
constexpr uint32 MaxElements = 1u << 16;
constexpr uint32 ParticleCount = 5;

RenderInstanceId Object() noexcept {
    return RenderInstanceId{SlotHandle{0, 1}};
}

RenderMaterialId TranslucentId() noexcept {
    return RenderMaterialId{SlotHandle{1, 1}};
}

float WordAsFloat(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

// 입자 다섯: 리본 0은 순 번호 0–2(구간 둘), 리본 1은 3–4(구간 하나)다. 단면은 폭 1인 평면이다.
struct RibbonData {
    RibbonData() noexcept {
        for (uint32 index = 0; index < ParticleCount; ++index) {
            values[index] = static_cast<float>(index) * 100.0f;
            tangents[index] = Vec4(1.0f, 0.0f, 0.0f, static_cast<float>(index) * 100.0f);
        }

        ribbons[0].start = Vec3d(0.0, 0.0, 0.0);
        ribbons[0].end = Vec3d(200.0, 0.0, 0.0);
        ribbons[0].segmentCount = 2;
        ribbons[0].lastIndex = 2;
        ribbons[1].start = Vec3d(400.0, 0.0, 0.0);
        ribbons[1].end = Vec3d(300.0, 0.0, 0.0);
        ribbons[1].firstSegment = 2;
        ribbons[1].segmentCount = 1;
        ribbons[1].firstIndex = 3;
        ribbons[1].lastIndex = 4;
        ribbons[1].uScale[1] = 3.0f;
        ribbons[1].uDistribution[0] = 0.25f;
        slice[0].position = Vec2(-0.5f, 0.0f);
        slice[1].position = Vec2(0.5f, 0.0f);
        slice[1].textureV = 1.0f;
        pairs[0] = RenderRibbonSlicePair{0, 1};

        ribbon.attributes.Bind(RenderRibbonAttribute::Position, 0);
        ribbon.sortedIndices = order;
        ribbon.tangentsAndDistances = tangents;
        ribbon.ribbonIndices = ribbonIndices;
        ribbon.segments = segments;
        ribbon.ribbons = ribbons;
        ribbon.sliceVertices = slice;
        ribbon.slicePairs = pairs;

        batch.object = Object();
        batch.material = renderer_test::DrawMaterialId;
        batch.shape = RenderParticleShape::Ribbon;
        batch.count = ParticleCount;
        batch.floatStride = ParticleCount;
        batch.ribbon = &ribbon;
    }

    RibbonData(const RibbonData&) = delete;
    RibbonData& operator=(const RibbonData&) = delete;

    RenderParticleFrame Frame() const noexcept {
        RenderParticleFrame frame;
        frame.values = values;
        frame.batches = Span<const RenderParticleBatch>(&batch, 1);
        return frame;
    }

    float values[ParticleCount * 3] = {};
    uint32 order[ParticleCount] = {4, 3, 2, 1, 0};
    Vec4 tangents[ParticleCount];
    uint32 ribbonIndices[ParticleCount] = {0, 0, 0, 1, 1};
    uint32 segments[3] = {0, 1, 3};
    RenderRibbonInfo ribbons[2];
    RenderRibbonSliceVertex slice[2];
    RenderRibbonSlicePair pairs[1];
    RenderRibbonBatch ribbon;
    RenderParticleBatch batch;
};

struct Bench {
    Bench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, render::GpuSceneDesc{64, 2}), table(allocator) {
        RenderInstanceAdd add;
        add.id = Object();
        add.desc.kind = render::RenderInstanceKind::Particles;
        add.desc.localToWorld = Mat4d::Identity();
        add.desc.localBounds.extent = Vec3d(100.0, 100.0, 100.0);
        add.desc.localBounds.sphereRadius = 174.0;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        ++frame;
        ready = scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool Build(const RibbonData& data) noexcept {
        ++frame;
        const bool built =
            table.Build(data.Frame(), settings, maxElements, meshes, materials, scene, frame)
                .IsOk() &&
            gpu.Update(scene, meshes, frame).IsOk();
        gpu.MarkUploaded();
        table.SetGpuRows(gpu);
        return built;
    }

    // 그 view의 구간 목록(나눔 수 뒤)이 expected와 같은가다.
    bool HasSegments(const ParticleSortView& view, uint32 subSegments,
                     Span<const uint32> expected) noexcept {
        table.BeginView(view);
        const Result<ParticleIndexRange> range = table.Indices(0, scene);
        if (!range || range.Value().count != expected.Size() * subSegments) {
            return false;
        }

        // 그릴 것이 없으면 목록도 없다.
        if (expected.IsEmpty()) {
            return range.Value().start == ParticleIdentityIndices;
        }

        const uint32* const list = table.Words().Data() + range.Value().start;
        bool same = list[0] == subSegments;
        for (usize index = 0; index < expected.Size(); ++index) {
            same = same && list[index + 1] == expected[index];
        }

        return same;
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    render::ParticleDrawTable table;
    ParticleDrawSettings settings;
    uint32 maxElements = MaxElements;
    uint64 frame = 0;
    bool ready = false;
};

// 곡률 반지름 100 cm인 호를 90° 도는 평균 구간이다.
RenderRibbonTessellation Curved() noexcept {
    RenderRibbonTessellation result;
    result.segmentAngle = math::Pi<float> * 0.5f;
    result.segmentCurvature = 100.0f;
    return result;
}

// 레코드와 표는 셰이더 배치 그대로다.
TEST(ParticleRibbonDraw_RecordLayout) {
    Bench bench;
    REQUIRE(bench.ready);
    RibbonData data;
    data.ribbon.attributes.Bind(RenderRibbonAttribute::PreviousFacing, 0);
    data.ribbon.settings.localSpace = true;
    data.ribbon.settings.geometryNormals = true;
    data.ribbon.settings.facing = render::RenderRibbonFacing::CustomSideVector;
    data.ribbon.settings.dynamicParameterMask = 0x21;
    data.ribbon.settings.uvs[1].distribution =
        render::RenderRibbonUvDistribution::TiledFromStartOverRibbonLength;
    data.ribbon.settings.uvs[1].vScale = 4.0f;
    data.batch.deltaSeconds = 0.5f;
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == 1);
    CHECK(bench.table.Draws()[0].slicePairs == 1);

    const uint32* const words = bench.table.Words().Data();
    const auto slot = [words](uint32 index) noexcept { return words + index * 4; };
    const uint32 valueStart = render::ParticleRibbonRecordUint4Count * 4;
    CHECK(slot(render::ParticleSpriteRecordValuesUint4)[0] == valueStart);
    CHECK(slot(render::ParticleSpriteRecordValuesUint4)[1] == ParticleCount);
    const uint32* const header = slot(render::ParticleSpriteRecordHeaderUint4);
    CHECK((header[0] & render::ParticleSpriteFlagLocalSpace) != 0);
    CHECK((header[0] & render::ParticleSpriteFlagAccurateMotion) == 0);
    CHECK((header[0] & render::ParticleRibbonFlagGeometryNormals) != 0);
    CHECK((header[0] & render::ParticleRibbonFlagFlipNormalToView) == 0);
    CHECK(((header[0] >> render::ParticleRibbonFacingShift) & render::ParticleRibbonFacingMask) ==
          render::ParticleRibbonFacingCustomSide);
    CHECK(((header[0] >> render::ParticleRibbonU0DistributionShift) &
           render::ParticleRibbonDistributionMask) == render::ParticleRibbonUniformDistribution);
    CHECK(((header[0] >> render::ParticleRibbonU1DistributionShift) &
           render::ParticleRibbonDistributionMask) ==
          render::ParticleRibbonTiledFromStartDistribution);
    CHECK(header[1] == 0x21 && header[3] == bench.gpu.GpuRowOf(0));
    CHECK(WordAsFloat(slot(render::ParticleSpriteRecordOriginHighUint4)[3]) == 0.5f);
    CHECK(WordAsFloat(slot(render::ParticleRibbonRecordVUint4)[2]) == 4.0f);

    const uint32* const offsets = slot(render::ParticleRibbonRecordOffsetsUint4);
    CHECK(offsets[render::ParticleRibbonAttributePosition] == 0);
    CHECK(offsets[render::ParticleRibbonAttributePreviousFacing] == 0);
    CHECK(offsets[render::ParticleRibbonAttributeFacing] == render::ParticleNoAttributeOffset);
    const uint32 defaults = render::ParticleRibbonRecordDefaultsUint4;
    CHECK(WordAsFloat(slot(defaults + render::ParticleRibbonAttributeWidth)[0]) == 1.0f);
    CHECK(WordAsFloat(slot(defaults + render::ParticleRibbonAttributeV0RangeOverride)[1]) == 1.0f);

    const uint32* const tables = slot(render::ParticleRibbonRecordTablesUint4);
    CHECK(tables[0] == valueStart + ParticleCount * 3);
    CHECK(words[tables[0]] == 4 && words[tables[0] + 4] == 0);
    CHECK(WordAsFloat(words[tables[1] + 2 * 4 + 3]) == 200.0f);
    CHECK(words[tables[2] + 3] == 1);
    const uint32* const second = words + tables[3] + render::ParticleRibbonInfoWords;
    CHECK(WordAsFloat(second[2]) == 0.25f && WordAsFloat(second[3]) == 3.0f);
    CHECK(second[6] == 3 && second[7] == 4);
    const uint32* const slice = slot(render::ParticleRibbonRecordSliceUint4);
    const uint32* const vertex = words + slice[0] + render::ParticleRibbonSliceVertexWords;
    CHECK(WordAsFloat(vertex[0]) == 0.5f && WordAsFloat(vertex[3]) == 1.0f);
    CHECK(WordAsFloat(vertex[4]) == 1.0f);
    CHECK(words[slice[1]] == (1u << 16) && slice[2] == 1);
    // 사각형이 하나면 대각선을 바꾸지 않는다.
    CHECK(slice[3] == 1);
}

// 리본이 하나면 리본 번호 표가 없어도 된다. 대각선은 뒤 절반 사각형만 바꾼다.
TEST(ParticleRibbonDraw_SingleRibbonAndFlip) {
    Bench bench;
    REQUIRE(bench.ready);
    RibbonData data;
    data.ribbon.ribbonIndices = {};
    data.ribbon.ribbons = Span<const RenderRibbonInfo>(data.ribbons, 1);
    const RenderRibbonSlicePair pairs[] = {{0, 1}, {1, 0}, {0, 1}};
    data.ribbon.slicePairs = pairs;
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == 1);
    CHECK(bench.table.Draws()[0].slicePairs == 3);
    const uint32* const words = bench.table.Words().Data();
    CHECK(words[render::ParticleRibbonRecordTablesUint4 * 4 + 2] == render::ParticleRibbonNoTable);
    CHECK(words[render::ParticleRibbonRecordSliceUint4 * 4 + 3] == 2);
    const uint32 expected[] = {0, 1};
    CHECK(bench.HasSegments(ParticleSortView{}, 1, expected));
}

// 계약을 어긴 묶음은 그리지 않고 센다. 구간이 없는 묶음은 위반이 아니고 그리지 않는다.
TEST(ParticleRibbonDraw_RejectsBrokenBatches) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    using Break = void (*)(RibbonData&, float) noexcept;
    const Break cases[] = {
        [](RibbonData& data, float) noexcept { data.batch.ribbon = nullptr; },
        [](RibbonData& data, float) noexcept {
            data.batch.sort.mode = render::RenderParticleSortMode::ViewDepth;
        },
        [](RibbonData& data, float) noexcept { data.batch.cull.distanceCulling = true; },
        [](RibbonData& data, float) noexcept { data.batch.cull.visibilityTagAttribute = 0; },
        [](RibbonData& data, float) noexcept { data.order[2] = ParticleCount; },
        [](RibbonData& data, float) noexcept { data.ribbon.sortedIndices = {}; },
        [](RibbonData& data, float) noexcept {
            data.ribbon.tangentsAndDistances = Span<const Vec4>(data.tangents, 4);
        },
        [](RibbonData& data, float) noexcept { data.ribbonIndices[1] = 2; },
        [](RibbonData& data, float) noexcept { data.ribbon.ribbonIndices = {}; },
        [](RibbonData& data, float) noexcept { data.ribbon.ribbons = {}; },
        [](RibbonData& data, float) noexcept { data.segments[1] = 2; },
        [](RibbonData& data, float) noexcept { data.ribbons[1].segmentCount = 2; },
        [](RibbonData& data, float) noexcept { data.ribbons[1].lastIndex = ParticleCount; },
        [](RibbonData& data, float) noexcept { data.ribbons[0].firstIndex = 3; },
        [](RibbonData& data, float value) noexcept {
            data.ribbons[0].start.x = static_cast<double>(value);
        },
        [](RibbonData& data, float) noexcept { data.pairs[0].second = 2; },
        [](RibbonData& data, float) noexcept { data.ribbon.slicePairs = {}; },
        [](RibbonData& data, float) noexcept {
            data.ribbon.sliceVertices = Span<const RenderRibbonSliceVertex>(data.slice, 1);
        },
        [](RibbonData& data, float) noexcept { data.ribbon.tessellation.maxFactor = 0; },
        [](RibbonData& data, float value) noexcept {
            data.ribbon.tessellation.segmentAngle = value;
        },
        [](RibbonData& data, float value) noexcept { data.ribbon.settings.uvs[1].vOffset = value; },
        [](RibbonData& data, float) noexcept {
            data.ribbon.attributes.Bind(RenderRibbonAttribute::Color, 0);
        }};
    for (const Break apply : cases) {
        Bench bench;
        REQUIRE(bench.ready);
        RibbonData data;
        apply(data, nan);
        REQUIRE(bench.Build(data));
        CHECK(bench.table.ContractViolations() == 1);
        CHECK(bench.table.Draws().IsEmpty());
    }

    Bench bench;
    REQUIRE(bench.ready);
    RibbonData data;
    data.ribbons[0].segmentCount = 0;
    data.ribbons[1].segmentCount = 0;
    REQUIRE(bench.Build(data));
    CHECK(bench.table.ContractViolations() == 0);
    CHECK(bench.HasSegments(ParticleSortView{}, 1, {}));
}

// 투명 리본은 view에 따라 구간을 거꾸로 놓고(UE UseInvertOrder), 리본끼리의 순서는 그대로다.
// 불투명과 그림자 view는 바꾸지 않는다.
TEST(ParticleRibbonDraw_TranslucentOrder) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    const renderer_test::TestMaterial translucent(bench.allocator, options);
    REQUIRE(translucent.ready && bench.materials.table.Add(TranslucentId(), translucent.Desc()));

    const uint32 plain[] = {0, 1, 3};
    const uint32 inverted[] = {1, 0, 3};
    // 카메라가 두 리본의 +X 쪽에 있다: 리본 0은 시작이 멀고 리본 1은 시작이 가깝다.
    ParticleSortView beyond;
    beyond.origin = Vec3d(1000.0, 0.0, 0.0);
    ParticleSortView shadow = beyond;
    shadow.sort = false;

    RibbonData opaque;
    opaque.ribbon.settings.drawDirection = RenderRibbonDrawDirection::BackToFront;
    REQUIRE(bench.Build(opaque));
    CHECK(bench.HasSegments(beyond, 1, plain));

    RibbonData data;
    data.batch.material = TranslucentId();
    data.ribbon.settings.drawDirection = RenderRibbonDrawDirection::BackToFront;
    REQUIRE(bench.Build(data));
    CHECK(bench.HasSegments(beyond, 1, inverted));
    CHECK(bench.HasSegments(ParticleSortView{}, 1, plain));
    CHECK(bench.HasSegments(shadow, 1, plain));

    data.ribbon.settings.drawDirection = RenderRibbonDrawDirection::FrontToBack;
    REQUIRE(bench.Build(data));
    CHECK(bench.HasSegments(beyond, 1, plain));
    CHECK(bench.HasSegments(ParticleSortView{}, 1, inverted));
}

// Volume 머티리얼을 쓰는 리본은 볼륨 안개에 그리기 하나로 들어간다(53.13d절 FU13d).
TEST(ParticleRibbonDraw_VolumeMaterialFillsTheFog) {
    Bench bench;
    REQUIRE(bench.ready);
    const renderer_test::TestMaterial volume(bench.allocator,
                                             renderer_test::VolumeMaterialOptions());
    const RenderMaterialId volumeId{SlotHandle{2, 1}};
    REQUIRE(volume.ready && bench.materials.table.Add(volumeId, volume.Desc()));
    RibbonData data;
    data.batch.material = volumeId;
    REQUIRE(bench.Build(data));
    const uint32 rows[] = {0};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> drawn(bench.allocator);
    REQUIRE(render::AppendInstanceBatches(
        bench.scene, bench.gpu, rows, render::MeshPass::VolumetricFogVoxelize, 1024,
        bench.allocator, indices, drawn, false, nullptr, 0, nullptr, 0, &bench.table));
    REQUIRE(drawn.Size() == 1);
    CHECK(drawn[0].particleDraw == 0 && drawn[0].material == volumeId);
}

// 나눔 수는 물체 bounds와 view의 거리로 정하고 instance 수에 곱한다. 값이 같은 view는 목록을 다시
// 쓰고, 배율이 다르면 새로 만든다. 목록 자리가 없으면 그리지 않는다.
TEST(ParticleRibbonDraw_SegmentsFollowTheView) {
    Bench bench;
    REQUIRE(bench.ready);
    RibbonData data;
    data.ribbon.tessellation = Curved();
    REQUIRE(bench.Build(data));
    ParticleSortView view;
    view.origin = Vec3d(50'100.0, 0.0, 0.0);
    const uint32 expected[] = {0, 1, 3};
    const uint32 far = RibbonTessellationFactor(Curved(), bench.settings, 50'000.0, 1.0);
    const uint32 zoomed = RibbonTessellationFactor(Curved(), bench.settings, 50'000.0, 100.0);
    REQUIRE(far < zoomed);
    CHECK(bench.HasSegments(view, far, expected));
    const usize words = bench.table.Words().Size();
    CHECK(bench.HasSegments(view, far, expected));
    CHECK(bench.table.Words().Size() == words);
    view.lodDistanceFactor = 100.0;
    CHECK(bench.HasSegments(view, zoomed, expected));

    // 레코드·값·표만 들어가는 장치 상한이면 목록 자리가 없다.
    REQUIRE(bench.Build(data));
    bench.maxElements = static_cast<uint32>(bench.table.Words().Size() + 3) / 4;
    REQUIRE(bench.Build(data));
    CHECK(bench.table.Draws().Size() == 1);
    CHECK(bench.HasSegments(ParticleSortView{}, 1, {}));
    CHECK(bench.table.DroppedBatches() == 1);
}

// 리본의 목록은 입자가 아니라 구간이므로 차례로 기록하지 않는다.
TEST(ParticleRibbonDraw_SegmentsAreNotAnOrder) {
    Bench bench;
    REQUIRE(bench.ready);
    RibbonData data;
    bench.table.SetRecordsOrder(true);
    REQUIRE(bench.Build(data));
    ParticleSortView view;
    view.view = render::ViewId{SlotHandle{0, 1}};
    const uint32 expected[] = {0, 1, 3};
    CHECK(bench.HasSegments(view, 1, expected));
    CHECK(bench.table.Orders().IsEmpty());
}

// UE FNiagaraRendererRibbons::CalculateTessellationFactor와 같은 값이다.
TEST(ParticleRibbonTessellation_MatchesTheFormula) {
    const ParticleDrawSettings settings;
    // 가까우면 절대 오차 0.5 cm: 90° / acos(100 / 100.5) = 15.72…→ 16.
    CHECK(RibbonTessellationFactor(Curved(), settings, 0.0, 1.0) == 16);
    // 멀면 화면 오차가 이긴다: 오차 20 cm에서 90° / acos(100 / 120) = 2.68 → 3이지만, 최소 각
    // 15°의 하한이 6이다.
    CHECK(RibbonTessellationFactor(Curved(), settings, 10'000.0, 1.0) == 6);
    ParticleDrawSettings wideAngle = settings;
    wideAngle.ribbonMinAngle = math::Pi<float>;
    CHECK(RibbonTessellationFactor(Curved(), wideAngle, 10'000.0, 1.0) == 3);
    // 배율이 크면(좁은 시야) 가까이 있는 것과 같다.
    CHECK(RibbonTessellationFactor(Curved(), wideAngle, 10'000.0, 1000.0) == 16);
    RenderRibbonTessellation overridden = Curved();
    overridden.distanceOverride = 10'000.0f;
    CHECK(RibbonTessellationFactor(overridden, wideAngle, 0.0, 1.0) == 3);

    // 비틀림이 더 크면 비틀림을 따른다.
    RenderRibbonTessellation twisted = Curved();
    twisted.segmentAngle = 0.01f;
    twisted.twistAngle = math::Pi<float> * 0.5f;
    twisted.twistCurvature = 100.0f;
    CHECK(RibbonTessellationFactor(twisted, settings, 0.0, 1.0) == 16);

    // 곧은 리본, 끈 설정, 상한.
    CHECK(RibbonTessellationFactor(RenderRibbonTessellation{}, settings, 0.0, 1.0) == 1);
    ParticleDrawSettings off = settings;
    off.ribbonTessellation = false;
    CHECK(RibbonTessellationFactor(Curved(), off, 0.0, 1.0) == 1);
    ParticleDrawSettings capped = settings;
    capped.ribbonMaxTessellation = 4;
    CHECK(RibbonTessellationFactor(Curved(), capped, 0.0, 1.0) == 4);

    // 사용자 설정: 상한과 고정. 고정은 곡률·CVar 켜기와 상관없고 CVar 상한은 지킨다.
    RenderRibbonTessellation custom = Curved();
    custom.automatic = false;
    custom.maxFactor = 5;
    CHECK(RibbonTessellationFactor(custom, settings, 0.0, 1.0) == 5);
    custom.segmentCurvature = 0.0f;
    custom.constantFactor = true;
    CHECK(RibbonTessellationFactor(custom, off, 0.0, 1.0) == 5);
    CHECK(RibbonTessellationFactor(custom, capped, 0.0, 1.0) == 4);
    // 화면 오차를 끄면 거리와 상관없고, 최소 각이 0이면 늘 상한이다.
    custom = Curved();
    custom.automatic = false;
    custom.screenSpace = false;
    custom.minAngle = math::Pi<float>;
    CHECK(RibbonTessellationFactor(custom, settings, 1.0e6, 1.0) == 16);
    custom.screenSpace = true;
    CHECK(RibbonTessellationFactor(custom, settings, 1.0e6, 1.0) == 1);
    custom.minAngle = 0.0f;
    CHECK(RibbonTessellationFactor(custom, settings, 1.0e6, 1.0) == 16);
}

// 상자까지의 거리다.
TEST(ParticleRibbonTessellation_DistanceToBounds) {
    const Vec3d center(10.0, 0.0, 0.0);
    const Vec3d extent(5.0, 5.0, 5.0);
    CHECK(render::DistanceToBounds(center, extent, Vec3d(12.0, 1.0, -4.0)) == 0.0);
    CHECK(render::DistanceToBounds(center, extent, Vec3d(0.0, 0.0, 0.0)) == 5.0);
    CHECK(render::DistanceToBounds(center, extent, Vec3d(18.0, 9.0, 0.0)) == 5.0);
}
} // namespace particle_ribbon_draw_tests_file
