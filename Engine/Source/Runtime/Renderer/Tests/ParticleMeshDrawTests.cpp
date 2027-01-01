#include "../../../../Shaders/Shared/ParticleMeshRecordLayout.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderMeshParticleBatch.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <TestSupport/Test.h>

// mesh 입자 그리기의 시험이다(Docs/Design/Renderer 53.13c절 FU13c): 묶음 검사, 레코드 배치, 섹션이
// 함께 쓰는 색인 목록, LOD 방식 넷, 메시 번호와 거리 컬링.
using namespace rocks;

namespace particle_mesh_draw_tests_file {

using render::ParticleDraw;
using render::ParticleDrawSettings;
using render::ParticleIdentityIndices;
using render::ParticleIndexRange;
using render::ParticleSortView;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMaterialId;
using render::RenderMeshId;
using render::RenderMeshParticleAttribute;
using render::RenderMeshParticleBatch;
using render::RenderMeshParticleLod;
using render::RenderMeshParticleLodMode;
using render::RenderMeshParticleSection;
using render::RenderParticleBatch;
using render::RenderParticleFrame;
using render::RenderParticleShape;
using render::SceneChangeList;

constexpr render::RenderSceneId Scene{7, 1, 0};
constexpr uint32 MaxElements = 1u << 16;
constexpr uint32 ParticleCount = 4;
constexpr uint32 MeshCount = 3;

RenderInstanceId Object() noexcept {
    return RenderInstanceId{SlotHandle{0, 1}};
}

RenderMeshId MeshId(uint32 index) noexcept {
    return RenderMeshId{SlotHandle{index, 1}};
}

// 뼈가 있는 메시다(입자로 그릴 수 없다).
RenderMeshId SkinnedMeshId() noexcept {
    return MeshId(MeshCount);
}

RenderMaterialId TranslucentId() noexcept {
    return RenderMaterialId{SlotHandle{1, 1}};
}

float WordAsFloat(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

// +X 위 100·300·2000·5000 cm에 있는 입자 넷이다. LOD마다 메시가 다르고 섹션은 둘이다.
struct MeshData {
    MeshData() noexcept {
        const float distances[ParticleCount] = {100.0f, 300.0f, 2000.0f, 5000.0f};
        for (uint32 index = 0; index < ParticleCount; ++index) {
            values[index] = distances[index];
            meshIndices[index] = static_cast<int32>(index % 2);
            for (uint32 axis = 0; axis < 3; ++axis) {
                values[(3 + axis) * ParticleCount + index] = 1.0f;
            }
        }

        sections[0].material = renderer_test::DrawMaterialId;
        sections[1].section = 1;
        sections[1].material = renderer_test::DrawMaterialId;
        const float screenSizes[MeshCount] = {1.0f, 0.5f, 0.1f};
        for (uint32 index = 0; index < MeshCount; ++index) {
            lods[index].mesh = MeshId(index);
            lods[index].screenSize = screenSizes[index];
            lods[index].sections = Span<const RenderMeshParticleSection>(sections, 1);
        }

        mesh.attributes.Bind(RenderMeshParticleAttribute::Position, 0);
        mesh.lods = Span<const RenderMeshParticleLod>(lods, 1);

        batch.object = Object();
        batch.shape = RenderParticleShape::Mesh;
        batch.count = ParticleCount;
        batch.floatStride = ParticleCount;
        batch.intStride = ParticleCount;
        batch.mesh = &mesh;
    }

    MeshData(const MeshData&) = delete;
    MeshData& operator=(const MeshData&) = delete;

    // LOD 셋을 mode로 고르게 한다.
    void UseLods(RenderMeshParticleLodMode mode) noexcept {
        mesh.lods = lods;
        mesh.lodMode = mode;
    }

    RenderParticleFrame Frame() const noexcept {
        RenderParticleFrame frame;
        frame.values = values;
        frame.intValues = meshIndices;
        frame.batches = Span<const RenderParticleBatch>(&batch, 1);
        return frame;
    }

    // 위치 셋과 배율 셋(SoA)이다.
    float values[ParticleCount * 6] = {};
    int32 meshIndices[ParticleCount] = {};
    RenderMeshParticleSection sections[2];
    RenderMeshParticleLod lods[MeshCount];
    RenderMeshParticleBatch mesh;
    RenderParticleBatch batch;
};

struct Bench {
    Bench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, render::GpuSceneDesc{64, 2}), table(allocator) {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        const renderer_test::TestMaterial translucent(allocator, options);
        ready = AddMeshes() && translucent.ready &&
                materials.table.Add(TranslucentId(), translucent.Desc()).IsOk();

        RenderInstanceAdd add;
        add.id = Object();
        add.desc.kind = render::RenderInstanceKind::Particles;
        add.desc.localToWorld = Mat4d::Identity();
        add.desc.localBounds.extent = Vec3d(60.0, 80.0, 0.0);
        add.desc.localBounds.sphereRadius = 100.0;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        ++frame;
        ready = ready && scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    // 반지름 100 cm, 섹션 둘인 정적 메시 셋과 skinned 메시 하나다.
    bool AddMeshes() noexcept {
        render::RenderVertexStreamDesc streams[3];
        const uint32 locations[] = {render::RenderMeshPositionLocation,
                                    render::RenderMeshBoneIndicesLocation,
                                    render::RenderMeshBoneWeightsLocation};
        const graphics::VertexFormat formats[] = {graphics::VertexFormat::Float3,
                                                  graphics::VertexFormat::UShort4,
                                                  graphics::VertexFormat::UByte4Unorm};
        const uint32 strides[] = {12, 8, 4};
        for (uint32 index = 0; index < 3; ++index) {
            streams[index].buffer = render::RenderBufferRef{SlotHandle{index, 1}};
            streams[index].stride = strides[index];
            streams[index].format = formats[index];
            streams[index].location = locations[index];
        }

        const render::RenderMeshSection sections[] = {{0, 36}, {36, 6}};
        render::RenderMeshDesc desc;
        desc.streams = Span<const render::RenderVertexStreamDesc>(streams, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{3, 1}};
        desc.sections = sections;
        desc.bounds.extent = Vec3d(60.0, 80.0, 0.0);
        desc.bounds.sphereRadius = 100.0;
        for (uint32 index = 0; index < MeshCount; ++index) {
            if (!meshes.Add(MeshId(index), desc)) {
                return false;
            }
        }

        desc.streams = streams;
        desc.boneCount = 1;
        desc.influencesPerVertex = render::RenderMeshInfluencesLow;
        return meshes.Add(SkinnedMeshId(), desc).IsOk();
    }

    bool Build(const MeshData& data) noexcept {
        ++frame;
        const bool built =
            table.Build(data.Frame(), settings, MaxElements, meshes, materials, scene, frame)
                .IsOk() &&
            gpu.Update(scene, meshes, frame).IsOk();
        gpu.MarkUploaded();
        table.SetGpuRows(gpu);
        return built;
    }

    // 그리기 하나의 입자 번호가 expected와 같은가다(목록이 없으면 0, 1, 2 …).
    bool HasOrder(uint32 draw, Span<const uint32> expected) noexcept {
        const Result<ParticleIndexRange> range = table.Indices(draw, scene);
        bool same = range.IsOk() && range.Value().count == expected.Size();
        for (uint32 index = 0; same && index < expected.Size(); ++index) {
            same = expected[index] == (range.Value().start == ParticleIdentityIndices
                                           ? index
                                           : table.Words()[range.Value().start + index]);
        }

        return same;
    }

    // 그리기 가운데 입자를 그리는 것의 번호다(하나가 아니면 그리기 수).
    uint32 OnlyDraw() noexcept {
        const uint32 count = static_cast<uint32>(table.Draws().Size());
        uint32 found = count;
        for (uint32 draw = 0; draw < count; ++draw) {
            const Result<ParticleIndexRange> range = table.Indices(draw, scene);
            if (range.IsOk() && range.Value().count != 0) {
                if (found != count) {
                    return count;
                }

                found = draw;
            }
        }

        return found;
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    render::ParticleDrawTable table;
    ParticleDrawSettings settings;
    uint64 frame = 0;
    bool ready = false;
};

// 화면 크기 = 지름 ÷ 거리인 원근 투영의 view다(반지름 100이면 LOD 1은 400 cm, LOD 2는 2000 cm를
// 넘을 때다).
ParticleSortView ViewAt(double distance) noexcept {
    ParticleSortView view;
    view.origin = Vec3d(-distance, 0.0, 0.0);
    view.viewToClip = Mat4d::FromRows(Vec4d(2.0, 0.0, 0.0, 0.0), Vec4d(0.0, 2.0, 0.0, 0.0),
                                      Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(0.0, 0.0, 10.0, 0.0));
    return view;
}

TEST(ParticleMeshDraw_RecordLayout) {
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    render::RenderMeshParticleSettings& settings = data.mesh.settings;
    settings.facing = render::RenderMeshParticleFacing::CameraPlane;
    settings.lockAxis = true;
    settings.lockedAxis = Vec3(0.0f, 3.0f, 0.0f);
    settings.accurateMotion = true;
    settings.dynamicParameterMask = 0x8001;
    settings.worldOrigin = Vec3d(1.0e7, 0.0, 0.0);
    settings.subImageSize = Vec2(4.0f, 2.0f);
    settings.meshScale = Vec3(1.0f, 2.0f, 3.0f);
    settings.meshRotation = Quat(0.0f, 0.0f, 2.0f, 0.0f);
    settings.meshOffset = Vec3(5.0f, 6.0f, 7.0f);
    data.mesh.attributes.Bind(RenderMeshParticleAttribute::PreviousScale, 3);
    data.batch.deltaSeconds = 0.25f;
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == 1);
    CHECK(bench.table.Draws()[0].mesh == MeshId(0));

    const auto slot = [&bench](uint32 index) noexcept {
        return bench.table.Words().Data() + index * 4;
    };
    CHECK(slot(render::ParticleSpriteRecordValuesUint4)[0] ==
          render::ParticleMeshRecordUint4Count * 4);
    CHECK(slot(render::ParticleSpriteRecordValuesUint4)[1] == ParticleCount);
    const uint32* const header = slot(render::ParticleSpriteRecordHeaderUint4);
    // Simulation 공간의 고정 축은 world 시뮬레이션이면 월드다.
    CHECK((header[0] & 0xFFu) ==
          (render::ParticleSpriteFlagAccurateMotion | render::ParticleMeshFlagLockedAxis |
           render::ParticleMeshFlagLockedAxisInWorld));
    CHECK(((header[0] >> render::ParticleMeshFacingShift) & render::ParticleMeshFacingMask) ==
          render::ParticleMeshFacingCameraPlane);
    CHECK(header[1] == 0x8001 && header[3] == bench.gpu.GpuRowOf(0));
    CHECK(WordAsFloat(slot(render::ParticleSpriteRecordOriginHighUint4)[0]) == 1.0e7f);
    CHECK(WordAsFloat(slot(render::ParticleSpriteRecordOriginHighUint4)[3]) == 0.25f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordSubImageUint4)[0]) == 4.0f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordSubImageUint4)[3]) == 0.5f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordScaleUint4)[2]) == 3.0f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordRotationUint4)[2]) == 1.0f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordOffsetUint4)[1]) == 6.0f);
    CHECK(WordAsFloat(slot(render::ParticleMeshRecordLockedAxisUint4)[1]) == 1.0f);

    const uint32* const offsets = slot(render::ParticleMeshRecordOffsetsUint4);
    CHECK(offsets[render::ParticleMeshAttributePosition] == 0);
    CHECK(offsets[render::ParticleMeshAttributePreviousScale] == 3);
    // 속성 밖의 남는 칸도 비어 있다.
    for (uint32 index = render::ParticleMeshAttributePreviousCameraOffset; index < 20; ++index) {
        CHECK(offsets[index] == render::ParticleNoAttributeOffset);
    }

    const uint32 defaults = render::ParticleMeshRecordDefaultsUint4;
    CHECK(WordAsFloat(slot(defaults + render::ParticleMeshAttributeRotation)[3]) == 1.0f);
    CHECK(WordAsFloat(slot(defaults + render::ParticleMeshAttributeScale)[0]) == 1.0f);
    CHECK(WordAsFloat(slot(defaults + render::ParticleMeshAttributeColor)[1]) == 1.0f);

    // local 시뮬레이션의 고정 축은 물체 공간이고, 메시 공간이 아닌 offset은 월드 벡터다.
    settings.localSpace = true;
    settings.meshOffsetSpace = render::RenderMeshParticleOffsetSpace::World;
    REQUIRE(bench.Build(data));
    const uint32 flags = slot(render::ParticleSpriteRecordHeaderUint4)[0];
    CHECK((flags & render::ParticleSpriteFlagLocalSpace) != 0);
    CHECK((flags & render::ParticleMeshFlagLockedAxisInWorld) == 0);
    CHECK((flags & render::ParticleMeshFlagOffsetInWorld) != 0);
}

// 섹션마다 그리기 하나이고 색인 목록은 함께 쓴다. 섹션 하나라도 투명이면 목록을 정렬한다.
TEST(ParticleMeshDraw_SectionsShareTheList) {
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    data.lods[0].sections = data.sections;
    data.sections[1].material = TranslucentId();
    data.sections[1].castShadow = false;
    data.batch.sort.mode = render::RenderParticleSortMode::ViewDistance;
    REQUIRE(bench.Build(data));
    const Span<const ParticleDraw> draws = bench.table.Draws();
    REQUIRE(draws.Size() == 2);
    CHECK(draws[0].meshSection == 0 && draws[1].meshSection == 1);
    CHECK(draws[0].material == renderer_test::DrawMaterialId);
    CHECK(draws[1].material == TranslucentId());
    CHECK(draws[0].recordElement == draws[1].recordElement);
    CHECK(draws[0].castShadow && !draws[1].castShadow);

    bench.table.BeginView(ViewAt(0.0));
    const uint32 farToNear[] = {3, 2, 1, 0};
    CHECK(bench.HasOrder(0, farToNear));
    const usize words = bench.table.Words().Size();
    CHECK(bench.HasOrder(1, farToNear));
    CHECK(bench.table.Words().Size() == words);

    // 묶음이 그림자를 끄면 섹션도 끈다.
    data.batch.castShadow = false;
    data.sections[1].material = renderer_test::DrawMaterialId;
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == 2);
    CHECK(!bench.table.Draws()[0].castShadow);
    // 투명이 없으면 정렬하지 않는다.
    bench.table.BeginView(ViewAt(0.0));
    const uint32 plain[] = {0, 1, 2, 3};
    CHECK(bench.HasOrder(0, plain));
}

// mesh 입자는 Additive여도 투명이면 정렬한다(sprite와 다르다 — UE와 같다).
TEST(ParticleMeshDraw_SortsEveryTranslucentBlend) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Additive;
    const renderer_test::TestMaterial additive(bench.allocator, options);
    const RenderMaterialId additiveId{SlotHandle{2, 1}};
    REQUIRE(additive.ready && bench.materials.table.Add(additiveId, additive.Desc()));
    MeshData data;
    data.sections[0].material = additiveId;
    data.batch.sort.mode = render::RenderParticleSortMode::ViewDistance;
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == 1);
    bench.table.BeginView(ViewAt(0.0));
    const uint32 farToNear[] = {3, 2, 1, 0};
    CHECK(bench.HasOrder(0, farToNear));
}

// Volume 머티리얼을 쓰는 mesh 묶음은 섹션마다 하나씩 볼륨 안개에 들어간다(53.13d절 FU13d). 표면
// 머티리얼을 쓰는 섹션은 빠진다.
TEST(ParticleMeshDraw_VolumeSectionsFillTheFog) {
    Bench bench;
    REQUIRE(bench.ready);
    const renderer_test::TestMaterial volume(bench.allocator,
                                             renderer_test::VolumeMaterialOptions());
    const RenderMaterialId volumeId{SlotHandle{2, 1}};
    REQUIRE(volume.ready && bench.materials.table.Add(volumeId, volume.Desc()));
    MeshData data;
    data.sections[1].material = volumeId;
    data.lods[0].sections = data.sections;
    REQUIRE(bench.Build(data));
    const uint32 rows[] = {0};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> drawn(bench.allocator);
    REQUIRE(render::AppendInstanceBatches(
        bench.scene, bench.gpu, rows, render::MeshPass::VolumetricFogVoxelize, 1024,
        bench.allocator, indices, drawn, false, nullptr, 0, nullptr, 0, &bench.table));
    REQUIRE(drawn.Size() == 1);
    const Span<const ParticleDraw> draws = bench.table.Draws();
    REQUIRE(drawn[0].particleDraw < draws.Size());
    CHECK(drawn[0].material == volumeId && draws[drawn[0].particleDraw].material == volumeId);
}

// 계약을 어긴 묶음은 그리지 않고 센다.
TEST(ParticleMeshDraw_RejectsBrokenBatches) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    using Break = void (*)(MeshData&, float) noexcept;
    const Break cases[] = {
        [](MeshData& data, float) noexcept { data.batch.mesh = nullptr; },
        [](MeshData& data, float) noexcept { data.batch.material = renderer_test::DrawMaterialId; },
        [](MeshData& data, float) noexcept { data.mesh.lods = {}; },
        [](MeshData& data, float) noexcept { data.mesh.lods = data.lods; },
        [](MeshData& data, float) noexcept { data.lods[0].mesh = MeshId(MeshCount + 1); },
        [](MeshData& data, float) noexcept { data.lods[0].mesh = SkinnedMeshId(); },
        [](MeshData& data, float) noexcept {
            data.UseLods(RenderMeshParticleLodMode::PerParticle);
            data.lods[2].screenSize = 0.6f;
        },
        [](MeshData& data, float) noexcept { data.lods[0].screenSize = -1.0f; },
        [](MeshData& data, float) noexcept { data.mesh.lodDistanceFactor = 0.0f; },
        [](MeshData& data, float value) noexcept { data.mesh.lodDistanceFactor = value; },
        [](MeshData& data, float) noexcept { data.sections[0].section = 2; },
        [](MeshData& data, float) noexcept {
            data.sections[0].material = RenderMaterialId{SlotHandle{9, 1}};
        },
        [](MeshData& data, float) noexcept { data.sections[0].overrideCount = 1; },
        [](MeshData& data, float) noexcept { data.mesh.meshIndexAttribute = 1; },
        [](MeshData& data, float value) noexcept { data.mesh.settings.meshScale.y = value; },
        [](MeshData& data, float) noexcept {
            data.mesh.settings.meshRotation = Quat(0.0f, 0.0f, 0.0f, 0.0f);
        },
        [](MeshData& data, float) noexcept {
            data.mesh.settings.lockAxis = true;
            data.mesh.settings.lockedAxis = Vec3();
        },
        [](MeshData& data, float) noexcept { data.mesh.settings.subImageSize.x = 0.0f; },
        [](MeshData& data, float) noexcept {
            data.mesh.attributes.Bind(RenderMeshParticleAttribute::Color, 3);
        }};
    for (const Break apply : cases) {
        Bench bench;
        REQUIRE(bench.ready);
        MeshData data;
        apply(data, nan);
        REQUIRE(bench.Build(data));
        CHECK(bench.table.ContractViolations() == 1);
        CHECK(bench.table.Draws().IsEmpty());
    }

    // 쓰지 않는 고정 축과 그릴 섹션이 없는 LOD는 위반이 아니다.
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    data.mesh.settings.lockedAxis = Vec3();
    data.lods[0].sections = {};
    REQUIRE(bench.Build(data));
    CHECK(bench.table.ContractViolations() == 0);
    CHECK(bench.table.Draws().IsEmpty());
}

// 묶음이 LOD 하나를 쓰는 방식은 그 LOD의 그리기만 모든 입자를 그린다.
TEST(ParticleMeshDraw_ObjectLods) {
    Bench bench;
    REQUIRE(bench.ready);
    for (const RenderMeshParticleLodMode mode :
         {RenderMeshParticleLodMode::ObjectBounds, RenderMeshParticleLodMode::ObjectOrigin}) {
        MeshData data;
        data.UseLods(mode);
        REQUIRE(bench.Build(data));
        REQUIRE(bench.table.Draws().Size() == MeshCount);
        bench.table.BeginView(ViewAt(390.0));
        CHECK(bench.OnlyDraw() == 0);
        bench.table.BeginView(ViewAt(410.0));
        CHECK(bench.OnlyDraw() == 1);
        const uint32 all[] = {0, 1, 2, 3};
        CHECK(bench.HasOrder(1, all));
        bench.table.BeginView(ViewAt(2010.0));
        CHECK(bench.OnlyDraw() == 2);
        CHECK(bench.table.Draws()[2].mesh == MeshId(2));

        // view와 묶음의 배율은 곱한다.
        data.mesh.lodDistanceFactor = 0.5f;
        REQUIRE(bench.Build(data));
        ParticleSortView narrow = ViewAt(410.0);
        bench.table.BeginView(narrow);
        CHECK(bench.OnlyDraw() == 0);
        narrow.lodDistanceFactor = 2.0;
        bench.table.BeginView(narrow);
        CHECK(bench.OnlyDraw() == 1);
    }

    // ObjectOrigin은 메시 bounds의 배율을 따르고 ObjectBounds는 물체 bounds만 본다.
    MeshData scaled;
    scaled.mesh.settings.boundsScale = Vec3(2.0f, 2.0f, 2.0f);
    scaled.UseLods(RenderMeshParticleLodMode::ObjectOrigin);
    REQUIRE(bench.Build(scaled));
    bench.table.BeginView(ViewAt(410.0));
    CHECK(bench.OnlyDraw() == 0);
    scaled.mesh.lodMode = RenderMeshParticleLodMode::ObjectBounds;
    REQUIRE(bench.Build(scaled));
    bench.table.BeginView(ViewAt(410.0));
    CHECK(bench.OnlyDraw() == 1);
}

// 입자마다 고르면 모든 입자가 정확히 한 LOD에 든다.
TEST(ParticleMeshDraw_PerParticleLods) {
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    data.UseLods(RenderMeshParticleLodMode::PerParticle);
    REQUIRE(bench.Build(data));
    REQUIRE(bench.table.Draws().Size() == MeshCount);
    // 거리 200·400(경계)·2100·5100이다.
    bench.table.BeginView(ViewAt(100.0));
    const uint32 nearest[] = {0, 1};
    const uint32 farthest[] = {2, 3};
    CHECK(bench.HasOrder(0, nearest));
    CHECK(bench.HasOrder(1, {}));
    CHECK(bench.HasOrder(2, farthest));
    bench.table.BeginView(ViewAt(110.0));
    const uint32 first[] = {0};
    const uint32 second[] = {1};
    CHECK(bench.HasOrder(0, first));
    CHECK(bench.HasOrder(1, second));
    CHECK(bench.HasOrder(2, farthest));

    // 입자 배율이 크면 멀어도 자세한 LOD다.
    data.mesh.attributes.Bind(RenderMeshParticleAttribute::Scale, 3);
    data.values[4 * ParticleCount + 3] = 100.0f;
    REQUIRE(bench.Build(data));
    bench.table.BeginView(ViewAt(110.0));
    const uint32 withLarge[] = {0, 3};
    const uint32 withoutLarge[] = {2};
    CHECK(bench.HasOrder(0, withLarge));
    CHECK(bench.HasOrder(2, withoutLarge));
}

// 입자마다 LOD를 고르면 LOD마다 차례를 하나씩 기록한다. 그린 입자만 들어간다.
TEST(ParticleMeshDraw_RecordsTheOrderPerLod) {
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    data.UseLods(RenderMeshParticleLodMode::PerParticle);
    bench.table.SetRecordsOrder(true);
    REQUIRE(bench.Build(data));
    ParticleSortView view = ViewAt(110.0);
    view.view = render::ViewId{SlotHandle{0, 1}};
    bench.table.BeginView(view);
    const uint32 particles[MeshCount][2] = {{0, 0}, {1, 0}, {2, 3}};
    const uint32 counts[MeshCount] = {1, 1, 2};
    for (uint32 lod = 0; lod < MeshCount; ++lod) {
        CHECK(bench.HasOrder(lod, Span<const uint32>(particles[lod], counts[lod])));
    }

    REQUIRE(bench.table.Orders().Size() == MeshCount);
    for (uint32 lod = 0; lod < MeshCount; ++lod) {
        const render::ParticleOrder& order = bench.table.Orders()[lod];
        CHECK(order.meshLod == lod && order.batch == 0 && !order.sorted && !order.IsIdentity());
        const Span<const uint32> indices = bench.table.OrderIndices(order);
        REQUIRE(indices.Size() == counts[lod]);
        for (uint32 at = 0; at < counts[lod]; ++at) {
            CHECK(indices[at] == particles[lod][at]);
        }
    }
}

// 메시 번호가 다른 입자는 뺀다. 거리는 입자 위치가 아니라 메시 구의 중심에서 잰다.
TEST(ParticleMeshDraw_MeshIndexAndDistance) {
    Bench bench;
    REQUIRE(bench.ready);
    MeshData data;
    data.mesh.meshIndexAttribute = 0;
    data.mesh.meshIndex = 1;
    REQUIRE(bench.Build(data));
    bench.table.BeginView(ViewAt(0.0));
    const uint32 odd[] = {1, 3};
    CHECK(bench.HasOrder(0, odd));

    data.mesh.meshIndexAttribute = render::RenderParticleNoAttribute;
    data.batch.cull.distanceCulling = true;
    data.batch.cull.maxDistance = 1200.0f;
    REQUIRE(bench.Build(data));
    bench.table.BeginView(ViewAt(0.0));
    const uint32 nearby[] = {0, 1};
    CHECK(bench.HasOrder(0, nearby));
    data.mesh.settings.meshOffset = Vec3(1000.0f, 0.0f, 0.0f);
    data.mesh.settings.meshOffsetSpace = render::RenderMeshParticleOffsetSpace::World;
    REQUIRE(bench.Build(data));
    bench.table.BeginView(ViewAt(0.0));
    const uint32 nearest[] = {0};
    CHECK(bench.HasOrder(0, nearest));
}
} // namespace particle_mesh_draw_tests_file
