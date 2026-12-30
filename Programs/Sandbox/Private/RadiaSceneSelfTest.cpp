#include "RadiaSceneSelfTest.h"

#include "CookedBenchShaders.h"
#include "DistanceFieldTestMesh.h"
#include "SandboxShaders.h"
#include "SelfTestMaterial.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderMeshCards.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererRadia.h>
#include <Renderer/RendererSystemSettings.h>
#include <Shared/RadiaSceneLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using shader::ShaderUint4;

constexpr uint32 RadiaTestSamples = 4096;
// Radia/RadiaSceneSample.rsf의 칸 수다.
constexpr uint32 RadiaTestInputUint4s = 2;
constexpr uint32 RadiaTestResultUint4s = 5;
constexpr uint32 RadiaTestScenes = 2;
// 카드가 있는 메시와 없는 메시다.
constexpr uint32 RadiaTestMeshes = 2;
constexpr uint32 RadiaCardMesh = 0;
constexpr uint32 RadiaPlainMesh = 1;
constexpr float RadiaTestExtent = 50.0f;

float RadiaFloatOf(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

uint32 NextRadiaRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return state >> 8u;
}

double RadiaRandomSigned(uint32& state) noexcept {
    return static_cast<double>(NextRadiaRandom(state) & 0xFFFFu) / 32767.5 - 1.0;
}

// 정육면체의 면마다 카드 하나를 둔다. 카드 상자는 면에서 안으로 10 cm다.
struct RadiaTestCards {
    RadiaTestCards() noexcept {
        for (uint32 direction = 0; direction < render::RenderMeshCardDirections; ++direction) {
            const float side = (direction & 1u) != 0 ? 45.0f : -45.0f;
            render::RenderMeshCard& card = cards[direction];
            card.center = direction / 2 == 0   ? Vec3(side, 0.0f, 0.0f)
                          : direction / 2 == 1 ? Vec3(0.0f, side, 0.0f)
                                               : Vec3(0.0f, 0.0f, side);
            card.halfExtent = Vec3(RadiaTestExtent, RadiaTestExtent, 5.0f);
            card.direction = direction;
        }

        desc.boundsMin = Vec3(-RadiaTestExtent, -RadiaTestExtent, -RadiaTestExtent);
        desc.boundsMax = Vec3(RadiaTestExtent, RadiaTestExtent, RadiaTestExtent);
        desc.cards = cards;
    }

    RadiaTestCards(const RadiaTestCards&) = delete;
    RadiaTestCards& operator=(const RadiaTestCards&) = delete;

    render::RenderMeshCard cards[render::RenderMeshCardDirections];
    render::RenderMeshCardsDesc desc;
};

// 표본 하나의 기대값이다.
struct ExpectedRadiaSample {
    uint32 card = 0;
    bool visible = false;
    uint32 meshCards = render::RadiaNoMeshCards;
    uint32 firstCard = 0;
    uint32 cardCount = 0;
    uint32 directionMask = 0;
    // 카드 앞면 위의 점이다(인스턴스 원점에 상대적인 world, 카드 평면 공간).
    Vec3d world;
    Vec3d onCard;
    float texelSize = 0.0f;
    double tolerance = 0.0;
};

// 장면 하나의 view·변경과 대조할 값이다.
struct RadiaSceneRun {
    explicit RadiaSceneRun(Allocator& allocator) noexcept : inputs(allocator), expected(allocator) {
    }

    render::RenderSceneId id;
    render::ViewDesc view;
    render::SceneChangeList changes;
    Array<ShaderUint4> inputs;
    Array<ExpectedRadiaSample> expected;
    render::RenderHandle output;
    render::RenderHandle sceneColor;
};

// 두 장면을 프레임마다 이어 그리고 Radia 표를 되읽는다.
//
// 사용 예:
//   RadiaSceneBench bench(device, allocator, set, "D3D12");
//   if (bench.Open(shaders::Host())) {
//       bench.runs[0].changes.adds = adds;
//       bench.Step("adds");
//   }
//   failures += bench.Close();
class RadiaSceneBench {
public:
    RadiaSceneBench(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                    const char* backend) noexcept
        : runs{RadiaSceneRun(allocator), RadiaSceneRun(allocator)}, device_(device),
          allocator_(allocator), set_(set), backend_(backend), handles_(allocator),
          pool_(allocator, device), arena_(allocator), cache_(allocator, device),
          scheduler_(allocator), renderer_(allocator, Desc(scheduler_)), gpu_(allocator, renderer_),
          material_(allocator), retired_(allocator), results_(allocator) {
        for (uint32 index = 0; index < RadiaTestScenes; ++index) {
            RadiaSceneRun& run = runs[index];
            run.id = render::RenderSceneId{3, index + 1, 0};
            run.view.id = render::ViewId{SlotHandle{index, 1}};
            run.view.post.antiAliasing = render::AntiAliasingMethod::None;
            SetViewSize(run, 64);
        }

        settings.radia.keepScene = true;
    }

    static void SetViewSize(RadiaSceneRun& run, int32 side) noexcept {
        run.view.renderSize = IntVec2(side, side);
        run.view.bufferSize = run.view.renderSize;
        run.view.outputSize = run.view.renderSize;
    }

    // project가 없으면 base pass가 돌지 않아 장면 색이 없다.
    bool Open(const render::EngineShaderHost& host, render::ShaderSet* project = nullptr) noexcept {
        Check(material_.ready, "the self-test material is built");
        renderer_.SetMaterialContext(&material_.context);
        Check(gpu_.Open(set_, project, host.SharedConstantSlots()).IsOk(),
              "the renderer opens with its shader sets");
        renderer_.SetDistanceFieldCaps(gpu_.DistanceFieldCapsFor(device_));
        ok_ = failures_ == 0;
        return ok_;
    }

    // 한 프레임을 그리고 두 장면의 표를 CPU 값과 견준다. 변경 행은 그 프레임에만 들어간다.
    bool Step(const char* step) noexcept {
        step_ = step;
        samples_ = true;
        if (ok_) {
            RenderFrame();
        }

        samples_ = false;
        for (RadiaSceneRun& run : runs) {
            if (ok_ && Read(run)) {
                Compare(run);
            }

            Retire(run.output);
        }

        return ok_;
    }

    // 한 프레임을 그리고 첫 장면의 후처리 앞 장면 색(RGBA16Float)을 읽는다.
    bool DrawImage(const char* step, Array<uint8>& out) noexcept {
        step_ = step;
        image_ = true;
        if (ok_) {
            RenderFrame();
        }

        image_ = false;
        RadiaSceneRun& run = runs[0];
        const usize bytes = static_cast<usize>(run.view.renderSize.x) * run.view.renderSize.y * 8;
        auto texture = handles_.Texture(run.sceneColor);
        const bool read =
            ok_ && texture && out.TryResize(bytes) &&
            device_.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), bytes)).IsOk();
        Check(read, "the scene color reads back");
        Retire(run.sceneColor);
        return read;
    }

    // 장치가 전역 거리장을 더는 지원하지 않는 것처럼 한 프레임을 그린다.
    void Disable() noexcept {
        step_ = "unsupported device";
        renderer_.SetDistanceFieldCaps(render::DistanceFieldCaps{});
        if (ok_) {
            RenderFrame();
        }

        render::RadiaSceneBinding binding;
        Check(!renderer_.Radia().IsActive() &&
                  !gpu_.RadiaScenes().FindBinding(runs[0].id, frame_, binding),
              "an unsupported device has no Radia scene");
    }

    const render::RadiaScene* Scene(uint32 run) const noexcept {
        return renderer_.Radia().FindScene(runs[run].id);
    }

    render::RenderMaterialAdd MaterialAdd() const noexcept {
        return material_.Add();
    }

    void Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures_;
            printf("  [FAIL] %s Radia scene, %s, frame %u: %s\n", backend_, step_, frame_, what);
        }
    }

    // 자원을 모두 놓고 실패 수를 돌려준다.
    uint32 Close() noexcept {
        Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
        Array<render::RenderHandle> removals(allocator_);
        const auto retire = [&](render::RenderHandle handle) noexcept {
            auto begun = handles_.BeginRetire(handle);
            if (begun) {
                render::ReleaseRetiredResource(device_, handle, begun.Value());
                (void)removals.TryPushBack(handle);
            }
        };
        for (const render::RenderHandle handle : retired_) {
            retire(handle);
        }

        Array<render::RenderHandle> closed(allocator_);
        gpu_.Close(device_, closed);
        for (const render::RenderHandle handle : closed) {
            retire(handle);
        }

        Check(device_.WaitIdle().IsOk(), "the device finishes the cleanup");
        for (const render::RenderHandle handle : removals) {
            Check(handles_.Remove(handle).IsOk(),
                  "retired handles are removed after GPU completion");
        }

        Check(handles_.Count() == 0, "the handle table is empty at the end");
        return failures_;
    }

    RadiaSceneRun runs[RadiaTestScenes];
    render::RendererSystemSettings settings;

private:
    static render::RendererDesc Desc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 16;
        return desc;
    }

    void Retire(render::RenderHandle& handle) noexcept {
        if (!handle.IsNull()) {
            (void)retired_.TryPushBack(handle);
            handle = render::RenderHandle{};
        }
    }

    void RenderFrame() noexcept {
        ++frame_;
        renderer_.SetSystemSettings(settings);
        gpu_.SetSystemSettings(settings);
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        render::RenderGraph graph(graphDesc);
        const render::SceneGpuFrame frame{device_, handles_, graph, cache_, set_, retired_, frame_};
        for (RadiaSceneRun& run : runs) {
            render::RendererFramePacket packet;
            packet.scene = run.id;
            packet.views = Span<const render::ViewDesc>(&run.view, 1);
            packet.changes = run.changes;
            Array<render::RendererSceneOutput> outputs(allocator_);
            ok_ = ok_ && renderer_.ApplyFrame(packet, frame_).IsOk() &&
                  gpu_.UploadScene(device_, handles_, packet.scene).IsOk() &&
                  gpu_.AddScenePasses(device_, handles_, graph, cache_, packet.scene, outputs,
                                      retired_)
                      .IsOk();
            run.changes = render::SceneChangeList{};
            Check(ok_, "the scene is applied and its passes are recorded");
            if (ok_ && samples_) {
                ok_ = MakeSamples(run) && AddSamplePass(frame, run);
                Check(ok_, "the sample pass is recorded");
            }

            if (ok_ && image_ && &run == &runs[0]) {
                auto exported = outputs.IsEmpty() || outputs[0].sceneColor.IsNull()
                                    ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                    : graph.ExportTexture(outputs[0].sceneColor);
                ok_ = exported.IsOk();
                run.sceneColor = ok_ ? exported.Value() : render::RenderHandle{};
                Check(ok_, "the scene color is exported");
            }
        }

        if (!ok_) {
            return;
        }

        const auto executed = graph.Execute();
        ok_ = executed.IsOk() && device_.WaitIdle().IsOk();
        Check(ok_, "the graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }
    }

    // CPU의 카드로 표본과 기대값을 만든다. 표본은 카드 묶음마다 카드를 돌아가며 고른다.
    bool MakeSamples(RadiaSceneRun& run) noexcept {
        const render::RadiaScene* radia = renderer_.Radia().FindScene(run.id);
        const render::GpuScene* gpuScene = renderer_.FindGpuScene(run.id);
        run.inputs.Clear();
        run.expected.Clear();
        if (radia == nullptr || gpuScene == nullptr || radia->PlacedCount() == 0 ||
            !run.inputs.TryReserve(usize{RadiaTestSamples} * RadiaTestInputUint4s) ||
            !run.expected.TryReserve(RadiaTestSamples)) {
            return false;
        }

        uint32 random = 20261224u + frame_;
        uint32 slot = 0;
        for (uint32 index = 0; index < RadiaTestSamples; ++index) {
            do {
                slot = (slot + 1) % radia->MeshCardsSlotCount();
            } while (!radia->HasMeshCards(slot));

            const render::RadiaMeshCards& placed = radia->MeshCards(slot);
            const uint32 cardIndex = placed.firstCard + NextRadiaRandom(random) % placed.cardCount;
            const render::RadiaCard& card = radia->Card(cardIndex);
            // 카드 밖의 점은 가장자리로 자른다.
            const float x = static_cast<float>(1.05 * RadiaRandomSigned(random));
            const float y = static_cast<float>(1.05 * RadiaRandomSigned(random));
            uint32 row = render::SceneInstanceGpuRow(*gpuScene, placed.instance);
            ExpectedRadiaSample sample;
            sample.card = cardIndex;
            const render::RadiaSurfaceCache& surface = radia->SurfaceCache();
            const uint32 level = surface.BaseLevel(cardIndex);
            sample.visible = level != 0;
            if (sample.visible) {
                const render::RadiaCardLevel& layout = surface.Level(cardIndex, level).layout;
                sample.texelSize =
                    0.5f * (card.halfExtent.x / static_cast<float>(1u << layout.levelX) +
                            card.halfExtent.y / static_cast<float>(1u << layout.levelY));
            }

            // 카드가 없는 인스턴스의 행도 섞는다. 0행이 그 인스턴스다.
            const uint32 plainRow = gpuScene->GpuRowOf(0);
            if (index % 16 == 0 && plainRow != render::NoGpuSceneRow &&
                radia->MeshCardsOf(0) == render::NoRadiaMeshCards) {
                row = plainRow;
            } else {
                sample.meshCards = slot;
                sample.firstCard = placed.firstCard;
                sample.cardCount = placed.cardCount;
                sample.directionMask = placed.directionMasks[card.direction];
                sample.onCard = Vec3d(double{x} * card.halfExtent.x, double{y} * card.halfExtent.y,
                                      card.halfExtent.z);
                sample.world = (card.origin - placed.origin) + Vec3d(card.axisX) * sample.onCard.x +
                               Vec3d(card.axisY) * sample.onCard.y +
                               Vec3d(card.axisZ) * sample.onCard.z;
                // 원점의 아래쪽 자리와 회전의 float 오차다.
                sample.tolerance =
                    1.0e-3 + 1.0e-6 * (sample.world.Length() + sample.onCard.Length());
            }

            (void)run.inputs.TryPushBack(ShaderUint4{cardIndex, row, index & 1u, 0});
            (void)run.inputs.TryPushBack(
                ShaderUint4{platform::BitCast<uint32>(x), platform::BitCast<uint32>(y), 0, 0});
            (void)run.expected.TryPushBack(sample);
        }

        return true;
    }

    bool AddSamplePass(const render::SceneGpuFrame& frame, RadiaSceneRun& run) noexcept {
        render::RenderGraph& graph = frame.graph;
        graphics::BufferDesc inputDesc;
        inputDesc.size = run.inputs.Size() * sizeof(ShaderUint4);
        inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
        graphics::BufferDesc outputDesc;
        outputDesc.size = usize{RadiaTestSamples} * RadiaTestResultUint4s * sizeof(ShaderUint4);
        outputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                           graphics::BufferUsage::Raw;
        auto input = graph.CreateBuffer(inputDesc, "RadiaSceneTestInputs");
        auto results = graph.CreateBuffer(outputDesc, "RadiaSceneTestResults");
        if (!input || !results ||
            !graph.UploadBuffer(input.Value(),
                                Span<const uint8>(reinterpret_cast<const uint8*>(run.inputs.Data()),
                                                  run.inputs.Size() * sizeof(ShaderUint4)))) {
            return false;
        }

        auto read = CreateRawView(graph, input.Value(), graphics::ViewAccess::Read);
        auto write = CreateRawView(graph, results.Value(), graphics::ViewAccess::ReadWrite);
        if (!read || !write ||
            !gpu_.RadiaScenes().RecordSample(frame, run.id, read.Value(), RadiaTestSamples,
                                             write.Value())) {
            return false;
        }

        auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::SrvCompute);
        run.output = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    }

    bool Read(const RadiaSceneRun& run) noexcept {
        const usize count = usize{RadiaTestSamples} * RadiaTestResultUint4s;
        auto buffer = handles_.Buffer(run.output);
        const bool read = buffer && results_.TryResize(count) &&
                          device_
                              .ReadBuffer(buffer.Value(), 0,
                                          Span<uint8>(reinterpret_cast<uint8*>(results_.Data()),
                                                      count * sizeof(ShaderUint4)))
                              .IsOk();
        Check(read, "the samples read back");
        return read;
    }

    static bool IsNear(const Vec3d& expected, const ShaderUint4& actual,
                       double tolerance) noexcept {
        const Vec3d value(RadiaFloatOf(actual.x), RadiaFloatOf(actual.y), RadiaFloatOf(actual.z));
        // NaN도 틀린 값이다.
        return value.IsFinite() && (value - expected).Length() <= tolerance;
    }

    void Compare(const RadiaSceneRun& run) noexcept {
        const double atlasTexels = static_cast<double>(settings.radia.atlasSize);
        uint32 wrongInstances = 0;
        uint32 wrongWorld = 0;
        uint32 wrongBack = 0;
        uint32 wrongTexels = 0;
        uint32 wrongPages = 0;
        uint32 wrongPlaces = 0;
        double worstPlace = 0.0;
        for (usize index = 0; index < run.expected.Size(); ++index) {
            const ExpectedRadiaSample& sample = run.expected[index];
            const ShaderUint4* values = results_.Data() + index * RadiaTestResultUint4s;
            const ShaderUint4& instance = values[2];
            wrongInstances +=
                instance.x == sample.meshCards && instance.y == sample.firstCard &&
                        (instance.z & render::RadiaMeshCardsCountMask) == sample.cardCount &&
                        instance.w == sample.directionMask
                    ? 0u
                    : 1u;
            wrongWorld += IsNear(sample.world, values[1], sample.tolerance) ? 0u : 1u;
            wrongBack += IsNear(sample.onCard, values[3], sample.tolerance) ? 0u : 1u;
            const bool found = values[0].z == 1u;
            if (found != sample.visible) {
                ++wrongPages;
                continue;
            }

            if (!found) {
                continue;
            }

            wrongTexels += math::Abs(RadiaFloatOf(values[1].w) - sample.texelSize) <=
                                   1.0e-4f * sample.texelSize
                               ? 0u
                               : 1u;
            wrongPages += values[3].w == sample.card ? 0u : 1u;
            // 페이지 표로 구한 자리와 카드 페이지의 두 상자로 구한 자리다. 페이지 가장자리에서는
            // 반 texel 안으로 자르므로 그만큼 다를 수 있다.
            const double place =
                math::Max(math::Abs(double{RadiaFloatOf(values[0].x)} - RadiaFloatOf(values[4].x)),
                          math::Abs(double{RadiaFloatOf(values[0].y)} - RadiaFloatOf(values[4].y)));
            const double difference = place * atlasTexels;
            wrongPlaces += difference <= 0.55 ? 0u : 1u;
            worstPlace = math::Max(worstPlace, difference);
        }

        if (wrongInstances + wrongWorld + wrongBack + wrongTexels + wrongPages + wrongPlaces != 0) {
            printf("    wrong of %u samples: instance %u, world %u, card space %u, texel size %u, "
                   "page %u, atlas place %u (worst %.3f texels)\n",
                   RadiaTestSamples, wrongInstances, wrongWorld, wrongBack, wrongTexels, wrongPages,
                   wrongPlaces, worstPlace);
        }

        Check(wrongInstances == 0, "the instance table leads to the mesh cards");
        Check(wrongWorld == 0, "the card positions equal the CPU cards");
        Check(wrongBack == 0, "world positions return to the card plane");
        Check(wrongTexels == 0, "the texel size equals the CPU level");
        Check(wrongPages == 0, "visible cards find a page of the same card");
        Check(wrongPlaces == 0, "the page table and the card pages point at the same texels");
    }

    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& set_;
    const char* backend_;
    const char* step_ = "open";
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    SelfTestMaterial material_;
    Array<render::RenderHandle> retired_;
    Array<ShaderUint4> results_;
    uint32 failures_ = 0;
    uint32 frame_ = 0;
    bool ok_ = true;
    bool samples_ = false;
    bool image_ = false;
};

render::RenderInstanceTransform MoveRadiaInstance(uint32 index,
                                                  const Mat4d& localToWorld) noexcept {
    render::RenderInstanceTransform transform;
    transform.id = render::RenderInstanceId{SlotHandle{index, 1}};
    transform.localToWorld = localToWorld;
    transform.actorWorldPosition = localToWorld.GetTranslation();
    return transform;
}

// 카드가 페이지를 여럿 쓰는가다.
bool HasPagedCard(const render::RadiaScene& scene) noexcept {
    for (uint32 card = 0; card < scene.CardSlotCount(); ++card) {
        if (scene.Card(card).meshCards == render::NoRadiaMeshCards) {
            continue;
        }

        const uint32 level = scene.SurfaceCache().BaseLevel(card);
        if (level != 0 && scene.SurfaceCache().Level(card, level).pageCount > 1) {
            return true;
        }
    }

    return false;
}

// 화면 가운데에서 정육면체의 +X 카드를 마주 보고 그 카드만 그린다.
void RunPlacementVisualization(RadiaSceneBench& bench, Span<const UniquePtr<FieldMesh>> meshes,
                               Allocator& allocator) noexcept {
    constexpr int32 Side = 256;
    constexpr double Distance = 200.0;
    constexpr uint32 Visualized = 9;
    // 앞면은 카메라에서 150 cm, 카드 상자의 뒷면은 160 cm에 있다. 화각이 90도라 화면 끝의 기울기는
    // 1이다.
    constexpr double Front = RadiaTestExtent / 150.0;
    constexpr double Back = RadiaTestExtent / 160.0;
    constexpr double Pixel = 2.0 / Side;
    const Vec3d center(0.0, 4000.0, 0.0);
    // 메시에는 정점 버퍼가 없으므로 그리지 않는 거리에 둔다. 카드는 그리는 거리와 상관없다.
    render::RenderInstanceAdd add =
        FieldInstance(Visualized, RadiaCardMesh, Mat4d::Translation(center));
    add.desc.minDrawDistance = 100000.0;
    const RadiaTestCards cards;
    render::RenderMeshAdd meshAdd;
    meshAdd.id = FieldMeshId(RadiaCardMesh);
    meshAdd.desc = meshes[RadiaCardMesh]->desc;
    meshAdd.desc.cards = &cards.desc;
    const render::RenderMaterialAdd materialAdd = bench.MaterialAdd();
    RadiaSceneRun& run = bench.runs[0];
    run.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    run.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
    run.changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    RadiaSceneBench::SetViewSize(run, Side);
    run.view.cameraLocation = center + Vec3d(Distance, 0.0, 0.0);
    run.view.cameraRotation = Rotator<double>(0.0, 180.0, 0.0);
    bench.settings.radia.placement = render::RadiaPlacementSettings{400.0f, -1, 1};

    Array<uint8> plain(allocator);
    Array<uint8> image(allocator);
    if (!bench.DrawImage("no visualization", plain)) {
        return;
    }

    run.view.radiaVisualization = render::RadiaVisualization::CardPlacement;
    if (!bench.DrawImage("card placement", image)) {
        return;
    }

    uint32 face = 0;
    uint32 wrongFace = 0;
    uint32 wrongOutside = 0;
    uint32 edges = 0;
    for (int32 index = 0; index < Side * Side; ++index) {
        const double x = math::Abs((index % Side + 0.5) * Pixel - 1.0);
        const double y = math::Abs((index / Side + 0.5) * Pixel - 1.0);
        const double slope = math::Max(x, y);
        const usize offset = static_cast<usize>(index) * 8;
        uint16 texel[4];
        platform::MemoryCopy(texel, image.Data() + offset, sizeof(texel));
        const float red = platform::PlatformMath::HalfToFloat(texel[0]);
        const float green = platform::PlatformMath::HalfToFloat(texel[1]);
        if (slope < Back - Pixel) {
            // 검은 배경에 불투명도 0.25로 그린 빨간 앞면이다.
            ++face;
            wrongFace +=
                math::Abs(red - 0.25f) < 0.01f && math::Abs(green - 0.0125f) < 0.01f ? 0u : 1u;
        } else if (slope > Front + Pixel) {
            wrongOutside +=
                platform::MemoryEquals(image.Data() + offset, plain.Data() + offset, 8) ? 0u : 1u;
        } else if (math::Abs(slope - Front) < Pixel && red > 0.9f) {
            ++edges;
        }
    }

    if (wrongFace + wrongOutside != 0) {
        printf("    %u of %u pixels of the face and %u pixels outside are wrong\n", wrongFace, face,
               wrongOutside);
    }

    bench.Check(face > 4000 && wrongFace == 0, "the face of the card is translucent red");
    bench.Check(wrongOutside == 0, "the pixels outside the card are untouched");
    // 앞면의 네 모서리는 저마다 화소 85개쯤이다.
    bench.Check(edges > 300, "the edges of the card are drawn");

    run.view.radiaVisualization = render::RadiaVisualization::None;
    if (bench.DrawImage("visualization off", image)) {
        bench.Check(image.Size() == plain.Size() &&
                        platform::MemoryEquals(image.Data(), plain.Data(), plain.Size()),
                    "the scene color is untouched without the visualization");
    }
}

// 카메라는 +X를 보고 물체는 모두 그 뒤에 있다(그리지 않는 메시다).
void RunRadiaSteps(RadiaSceneBench& bench, Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Quatd other = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1);
    const Vec3d remote(12345678.25, -8765432.5, 4321.75);
    const auto at = [](double x, double y, double z) noexcept {
        return Mat4d::Translation(Vec3d(x, y, z));
    };
    const render::RenderInstanceAdd firstAdds[] = {
        FieldInstance(0, RadiaPlainMesh, at(-300.0, 0.0, 0.0)),
        FieldInstance(1, RadiaCardMesh, at(-150.0, 0.0, 0.0)),
        FieldInstance(2, RadiaCardMesh, MakeRotation(turn) * at(-400.0, 220.0, 30.0)),
        FieldInstance(3, RadiaCardMesh,
                      Mat4d::Scale(Vec3d(2.0, 0.5, 3.0)) * MakeRotation(other) *
                          at(-700.0, -360.0, 60.0)),
        FieldInstance(4, RadiaCardMesh,
                      Mat4d::Scale(Vec3d(-1.5, 1.5, 1.0)) * MakeRotation(turn) *
                          at(-900.0, 500.0, -100.0)),
        // 바닥처럼 큰 카드다. 페이지를 여럿 쓴다.
        FieldInstance(5, RadiaCardMesh,
                      Mat4d::Scale(Vec3d(60.0, 40.0, 1.0)) * at(-3200.0, 0.0, -160.0)),
        FieldInstance(6, RadiaCardMesh,
                      Mat4d::Scale(Vec3d(0.4, 0.7, 0.5)) * MakeRotation(other) *
                          at(-60.0, 90.0, 20.0))};
    const render::RenderInstanceAdd secondAdds[] = {
        FieldInstance(0, RadiaPlainMesh, at(-200.0, 0.0, 0.0) * Mat4d::Translation(remote)),
        FieldInstance(1, RadiaCardMesh,
                      Mat4d::Scale(Vec3d(1.0, -2.0, 1.0)) * MakeRotation(turn) *
                          at(-250.0, 100.0, 0.0) * Mat4d::Translation(remote))};
    render::RenderMeshAdd meshAdds[RadiaTestMeshes];
    for (uint32 index = 0; index < RadiaTestMeshes; ++index) {
        meshAdds[index].id = FieldMeshId(index);
        meshAdds[index].desc = meshes[index]->desc;
    }

    const RadiaTestCards cards;
    meshAdds[RadiaCardMesh].desc.cards = &cards.desc;
    const render::RenderMaterialAdd materialAdd = bench.MaterialAdd();
    RadiaSceneRun& first = bench.runs[0];
    RadiaSceneRun& second = bench.runs[1];
    second.view.cameraLocation = remote;
    first.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    first.changes.meshAdds = meshAdds;
    first.changes.adds = firstAdds;
    second.changes.adds = secondAdds;
    if (!bench.Step("adds")) {
        return;
    }

    bench.Check(bench.Scene(0)->PlacedCount() == 6 && bench.Scene(1)->PlacedCount() == 1,
                "every instance with cards is placed");
    if (!bench.Step("settled")) {
        return;
    }

    bench.Check(HasPagedCard(*bench.Scene(0)), "the large cards use several pages");

    const render::RenderInstanceTransform moves[] = {
        MoveRadiaInstance(1, MakeRotation(other) * at(-500.0, -40.0, 80.0)),
        MoveRadiaInstance(6, Mat4d::Scale(Vec3d(1.0, 1.0, -1.0)) * at(-120.0, 60.0, 0.0))};
    const render::RenderInstanceId removed{SlotHandle{3, 1}};
    first.changes.transforms = moves;
    first.changes.removes = Span<const render::RenderInstanceId>(&removed, 1);
    if (!bench.Step("moves and a removal")) {
        return;
    }

    // 뺀 자리를 다른 세대가 이어 쓴다.
    render::RenderInstanceAdd again =
        FieldInstance(3, RadiaCardMesh, MakeRotation(turn) * at(-260.0, -260.0, 0.0));
    again.id = render::RenderInstanceId{SlotHandle{3, 2}};
    const render::RenderInstanceAdd extra = FieldInstance(7, RadiaCardMesh, at(-800.0, 0.0, 300.0));
    const render::RenderInstanceAdd laterAdds[] = {again, extra};
    first.changes.adds = laterAdds;
    if (!bench.Step("recycled rows")) {
        return;
    }

    // 멀어지면 카드의 해상도가 낮아진다.
    first.view.cameraLocation = Vec3d(3000.0, 0.0, 0.0);
    if (!bench.Step("camera move") || !bench.Step("camera move settled")) {
        return;
    }

    bench.settings.radia.atlasSize = 2048;
    if (!bench.Step("smaller atlas")) {
        return;
    }

    bench.Disable();
}

uint32 RunPlacementChecks(const char* name, graphics::Device& device, Allocator& allocator,
                          Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    CookedBenchShaders cooked(allocator, device);
    char label[64];
    snprintf(label, sizeof(label), "%s Radia scene", name);
    const CookedBenchShaders::State state = cooked.Open(label);
    if (state != CookedBenchShaders::State::Ready) {
        return state == CookedBenchShaders::State::Failed ? 1u : 0u;
    }

    auto bench =
        UniquePtr<RadiaSceneBench>::TryMake(allocator, device, allocator, cooked.Engine(), name);
    if (!bench) {
        printf("  [FAIL] %s: out of memory\n", label);
        return 1;
    }

    if (bench.Value()->Open(cooked.Host(), cooked.Project())) {
        RunPlacementVisualization(*bench.Value(), meshes, allocator);
    }

    return bench.Value()->Close();
}

} // namespace

uint32 RunRadiaSceneChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    if (!render::DistanceFieldCapsOf(device).global) {
        printf("  [NOT RUN] %s Radia scene: the device cannot build the global distance field\n",
               name);
        const bool allowed = device.Info().backend == graphics::Backend::OpenGL ||
                             device.Info().backend == graphics::Backend::D3D11;
        if (!allowed) {
            printf("  [FAIL] %s: every backend but OpenGL and D3D11 supports the Radia scene\n",
                   name);
        }

        return allowed ? 0u : 1u;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s Radia scene: the active engine shader set is ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    UniquePtr<FieldMesh> meshes[RadiaTestMeshes];
    for (UniquePtr<FieldMesh>& mesh : meshes) {
        auto made = UniquePtr<FieldMesh>::TryMake(allocator, allocator);
        if (!made || !made.Value()->Build(FieldShape::Box)) {
            printf("  [FAIL] %s Radia scene: the test meshes are built\n", name);
            return 1;
        }

        mesh = Move(made.Value());
    }

    auto bench = UniquePtr<RadiaSceneBench>::TryMake(allocator, device, allocator, *set, name);
    if (!bench) {
        printf("  [FAIL] %s Radia scene: out of memory\n", name);
        return 1;
    }

    const Span<const UniquePtr<FieldMesh>> meshSpan(meshes, RadiaTestMeshes);
    if (bench.Value()->Open(shaders::Host())) {
        RunRadiaSteps(*bench.Value(), meshSpan);
    }

    uint32 failures = bench.Value()->Close();
    bench.Value().Reset();
    failures += RunPlacementChecks(name, device, allocator, meshSpan);
    if (device.ValidationErrorCount() != validationBefore) {
        ++failures;
        printf("  [FAIL] %s Radia scene: validation errors were reported\n", name);
    }

    return failures;
}

} // namespace sandbox
