#include "GlobalDistanceFieldSelfTest.h"

#include "CookedBenchShaders.h"
#include "DistanceFieldTestMesh.h"
#include "DistanceFieldTestTerrain.h"
#include "DistanceFieldTraceProbe.h"
#include "GlobalDistanceFieldComparer.h"
#include "SandboxShaders.h"
#include "SelfTestMaterial.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSystemSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using shader::ShaderFloat4;

constexpr uint32 GlobalFieldMeshCount = 4;
// 처음부터 있는 메시 수다. 마지막 것은 늦게 온다.
constexpr uint32 GlobalFieldFirstMeshes = 3;
constexpr uint32 GlobalFieldLateMesh = 3;
constexpr uint32 GlobalFieldTwoSidedMesh = 2;
constexpr uint32 GlobalFieldSampleCount = 4096;
constexpr uint32 GlobalFieldSampleResults = 2;
constexpr uint32 GlobalFieldAllClipmaps = render::MaxGlobalDistanceFieldClipmaps;

uint32 NextGlobalFieldRandom(uint32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return state >> 8u;
}

double GlobalFieldRandomSigned(uint32& state) noexcept {
    return static_cast<double>(NextGlobalFieldRandom(state) & 0xFFFFu) / 32767.5 - 1.0;
}

// 장면 하나와 view 하나를 프레임마다 이어 그리고, 전역 거리장을 되읽는다.
//
// 사용 예:
//   GlobalFieldBench bench(device, allocator, set, meshes, "D3D12");
//   if (bench.Open(shaders::Host())) {
//       bench.changes.adds = adds;
//       bench.Step("adds", 1);       // 한 프레임을 그리고 견준다
//   }
//   failures += bench.Close();
class GlobalFieldBench {
public:
    GlobalFieldBench(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                     Span<const UniquePtr<FieldMesh>> meshes, const char* backend) noexcept
        : device_(device), allocator_(allocator), set_(set), backend_(backend), handles_(allocator),
          pool_(allocator, device), arena_(allocator), cache_(allocator, device),
          scheduler_(allocator), renderer_(allocator, Desc(scheduler_)), gpu_(allocator, renderer_),
          material_(allocator), retired_(allocator), textures_(allocator),
          comparer_(allocator, meshes), traces_(allocator), inputs_(allocator),
          results_(allocator) {
        view.id = render::ViewId{SlotHandle{0, 1}};
        SetViewSize(64);
        view.post.antiAliasing = render::AntiAliasingMethod::None;
    }

    void SetViewSize(int32 side) noexcept {
        view.renderSize = IntVec2(side, side);
        view.bufferSize = view.renderSize;
        view.outputSize = view.renderSize;
    }

    // project가 없으면 base pass가 돌지 않아 장면 색이 없다.
    bool Open(const render::EngineShaderHost& host, render::ShaderSet* project = nullptr) noexcept {
        Check(material_.ready, "the self-test material is built");
        renderer_.SetMaterialContext(&material_.context);
        Check(gpu_.Open(set_, project, host.SharedConstantSlots()).IsOk(),
              "the renderer opens with its shader sets");
        renderer_.SetDistanceFieldCaps(gpu_.DistanceFieldCapsFor(device_));
        return ok_;
    }

    // 지형이 읽는 텍스처를 올린다. Close가 놓는다. 실패하면 null이다.
    render::RenderTextureRef AddTexture(const graphics::TextureDesc& desc,
                                        Span<const uint8> pixels) noexcept {
        auto handle = handles_.Reserve(render::RenderResourceKind::Texture);
        auto texture = device_.CreateTexture(desc, pixels);
        ok_ = ok_ && handle && texture && handles_.BindTexture(handle.Value(), texture.Value()) &&
              textures_.TryPushBack(handle.Value());
        Check(ok_, "the terrain texture is created");
        return ok_ ? render::RenderTextureRef{handle.Value().slot} : render::RenderTextureRef{};
    }

    // 프레임들을 그린다. 변경 행은 첫 프레임에만 들어간다.
    bool Render(uint32 frames) noexcept {
        for (uint32 index = 0; ok_ && index < frames; ++index) {
            RenderFrame();
            changes = render::SceneChangeList{};
        }

        return ok_;
    }

    // 프레임들을 그리고 앞의 clipmapCount개를 CPU 계산과 견준다.
    void Step(const char* step, uint32 frames,
              uint32 clipmapCount = GlobalFieldAllClipmaps) noexcept {
        step_ = step;
        samples_ = true;
        if (!Render(frames)) {
            return;
        }

        comparer_.SetTerrains(terrainImages, settings.distanceFields.global.terrainThickness);
        const render::GlobalDistanceFieldViewState* state = State();
        const bool read = state != nullptr &&
                          comparer_.Read(device_, handles_, Handles(), state->clipmaps) &&
                          comparer_.CollectObjects(renderer_.DistanceFields(), scene);
        Check(read, "the global distance field reads back");
        if (read) {
            failures_ += comparer_.Compare(step, clipmapCount);
            CompareSamples();
            if (traced_) {
                char label[96];
                snprintf(label, sizeof(label), "%s global distance field, %s", backend_, step);
                failures_ +=
                    traces_.CompareGlobal(label, comparer_.Data(), settings.distanceFields.global);
            }
        }

        samples_ = false;
    }

    // 한 프레임을 그리고 후처리 앞의 장면 색(RGBA16Float)을 읽는다.
    bool DrawImage(const char* step, Array<uint8>& out) noexcept {
        step_ = step;
        image_ = true;
        const bool drawn = Render(1);
        image_ = false;
        const usize bytes = static_cast<usize>(view.renderSize.x) * view.renderSize.y * 8;
        auto texture = handles_.Texture(sceneColor_);
        const bool read =
            drawn && texture && out.TryResize(bytes) &&
            device_.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), bytes)).IsOk();
        Check(read, "the scene color reads back");
        if (!sceneColor_.IsNull()) {
            (void)retired_.TryPushBack(sceneColor_);
            sceneColor_ = render::RenderHandle{};
        }

        return read;
    }

    const render::GlobalDistanceFieldViewState* State() noexcept {
        return renderer_.DistanceFields().FindGlobalView(scene, view.id);
    }

    render::GlobalDistanceFieldHandles Handles() noexcept {
        return gpu_.GlobalDistanceFields().Handles(scene, view.id);
    }

    const GlobalDistanceFieldComparer& Comparer() const noexcept {
        return comparer_;
    }

    const render::MeshDistanceFieldStreaming& Streaming() noexcept {
        return renderer_.DistanceFields().Streaming();
    }

    render::RenderMaterialAdd MaterialAdd() const noexcept {
        return material_.Add();
    }

    void Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures_;
            printf("  [FAIL] %s global distance field, %s, frame %u: %s\n", backend_, step_, frame_,
                   what);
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

        for (const render::RenderHandle handle : textures_) {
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

    render::RenderSceneId scene{2, 1, 0};
    render::ViewDesc view;
    render::RendererSystemSettings settings;
    render::SceneChangeList changes;
    // AddTexture로 올린 지형 텍스처의 CPU 짝이다.
    render::GlobalFieldTerrainImages terrainImages;

private:
    static render::RendererDesc Desc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 16;
        return desc;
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
        render::RendererFramePacket packet;
        packet.scene = scene;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        packet.changes = changes;
        Array<render::RendererSceneOutput> outputs(allocator_);
        ok_ = renderer_.ApplyFrame(packet, frame_).IsOk() &&
              gpu_.UploadScene(device_, handles_, packet.scene).IsOk() &&
              gpu_.AddScenePasses(device_, handles_, graph, cache_, packet.scene, outputs, retired_)
                  .IsOk();
        Check(ok_, "the scene is applied and its passes are recorded");
        if (ok_ && samples_) {
            const render::SceneGpuFrame frame{device_, handles_, graph, cache_,
                                              set_,    retired_, frame_};
            ok_ = AddSamplePass(frame);
            Check(ok_, "the sample pass is recorded");
            const render::GlobalDistanceFieldViewState* state = State();
            ok_ = ok_ && state != nullptr &&
                  traces_.RecordGlobal(gpu_.GlobalDistanceFields(), frame, scene, view,
                                       state->clipmaps.Layout());
            Check(ok_, "the trace pass is recorded");
        }

        if (ok_ && image_) {
            auto exported = outputs.IsEmpty() || outputs[0].sceneColor.IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                : graph.ExportTexture(outputs[0].sceneColor);
            ok_ = exported.IsOk();
            sceneColor_ = ok_ ? exported.Value() : render::RenderHandle{};
            Check(ok_, "the scene color is exported");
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

        if (samples_) {
            ReadSamples();
            traced_ = traces_.Read(device_, handles_, retired_) && ok_;
            Check(traced_, "the traces read back");
        }
    }

    // clipmap마다 고루 놓은 표본 자리를 만들고 표본 CS를 넣는다.
    bool AddSamplePass(const render::SceneGpuFrame& frame) noexcept {
        const render::GlobalDistanceFieldViewState* state = State();
        inputs_.Clear();
        if (state == nullptr || !inputs_.TryReserve(GlobalFieldSampleCount)) {
            return false;
        }

        const render::GlobalDistanceFieldLayout& layout = state->clipmaps.Layout();
        uint32 random = 20261224u + frame_;
        for (uint32 index = 0; index < GlobalFieldSampleCount; ++index) {
            // 마지막 clipmap보다 조금 밖도 본다.
            const double extent = layout.Extent(index % layout.clipmapCount) * 1.05;
            const double x = GlobalFieldRandomSigned(random) * extent;
            const double y = GlobalFieldRandomSigned(random) * extent;
            const double z = GlobalFieldRandomSigned(random) * extent;
            (void)inputs_.TryPushBack(ShaderFloat4{static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(z), 0.0f});
        }

        render::RenderGraph& graph = frame.graph;
        graphics::BufferDesc inputDesc;
        inputDesc.size = inputs_.Size() * sizeof(ShaderFloat4);
        inputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
        graphics::BufferDesc outputDesc;
        outputDesc.size = inputDesc.size * GlobalFieldSampleResults;
        outputDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                           graphics::BufferUsage::Raw;
        auto input = graph.CreateBuffer(inputDesc, "GlobalDistanceFieldTestInputs");
        auto results = graph.CreateBuffer(outputDesc, "GlobalDistanceFieldTestResults");
        if (!input || !results ||
            !graph.UploadBuffer(input.Value(),
                                Span<const uint8>(reinterpret_cast<const uint8*>(inputs_.Data()),
                                                  inputs_.Size() * sizeof(ShaderFloat4)))) {
            return false;
        }

        auto read = CreateRawView(graph, input.Value(), graphics::ViewAccess::Read);
        auto write = CreateRawView(graph, results.Value(), graphics::ViewAccess::ReadWrite);
        if (!read || !write ||
            !gpu_.GlobalDistanceFields().RecordSample(frame, scene, view.id, read.Value(),
                                                      GlobalFieldSampleCount, write.Value())) {
            return false;
        }

        auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::SrvCompute);
        output_ = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    }

    void ReadSamples() noexcept {
        auto buffer = handles_.Buffer(output_);
        const usize count = usize{GlobalFieldSampleCount} * GlobalFieldSampleResults;
        const bool read = ok_ && buffer && results_.TryResize(count) &&
                          device_
                              .ReadBuffer(buffer.Value(), 0,
                                          Span<uint8>(reinterpret_cast<uint8*>(results_.Data()),
                                                      count * sizeof(ShaderFloat4)))
                              .IsOk();
        Check(read, "the samples read back");
        if (!output_.IsNull()) {
            (void)retired_.TryPushBack(output_);
            output_ = render::RenderHandle{};
        }
    }

    // 표본 CS의 값을 되읽은 자원의 CPU 표본과 견준다.
    void CompareSamples() noexcept {
        const render::GlobalDistanceFieldData data = comparer_.Data();
        uint32 wrongClipmaps = 0;
        uint32 wrongDistances = 0;
        uint32 wrongNearest = 0;
        uint32 wrongMips = 0;
        uint32 wrongNormals = 0;
        uint32 wrongCoverage = 0;
        uint32 inside = 0;
        for (uint32 index = 0; index < GlobalFieldSampleCount; ++index) {
            const ShaderFloat4& input = inputs_[index];
            const ShaderFloat4& distances = results_[usize{index} * GlobalFieldSampleResults];
            const ShaderFloat4& surface = results_[usize{index} * GlobalFieldSampleResults + 1];
            const Vec3d position = view.cameraLocation + Vec3d(input.x, input.y, input.z);
            const uint32 clipmap = render::GlobalDistanceFieldClipmapOf(data, position);
            if (distances.y != static_cast<float>(clipmap)) {
                ++wrongClipmaps;
                continue;
            }

            if (clipmap == data.layout.clipmapCount) {
                wrongNearest += distances.x == 0.0f ? 0u : 1u;
                continue;
            }

            ++inside;
            // 보간 가중 8 bit의 오차다: 축마다 이웃 voxel의 차이의 1/256이다.
            const double voxel = data.layout.VoxelSize(clipmap);
            const double influence = data.layout.InfluenceRadius(clipmap);
            const double tolerance = voxel * 0.03 + influence * 1.0e-4;
            const double distance = render::SampleGlobalDistanceField(data, position, clipmap);
            wrongDistances += IsWithin(distance, distances.z, tolerance) ? 0u : 1u;
            // 폭의 끝에 가까우면 다음 clipmap을 읽을지가 갈린다.
            if (distance < influence * 0.98) {
                wrongNearest += IsWithin(render::DistanceToGlobalSurface(data, position),
                                         distances.x, tolerance)
                                    ? 0u
                                    : 1u;
            }

            const double mipRange = influence * data.layout.mipFactor;
            wrongMips += IsWithin(render::SampleGlobalDistanceFieldMip(data, position, clipmap),
                                  distances.w, mipRange * 0.02)
                             ? 0u
                             : 1u;
            wrongCoverage +=
                IsWithin(render::SampleGlobalDistanceFieldCoverage(data, position, clipmap),
                         surface.w, 0.02)
                    ? 0u
                    : 1u;
            if (math::Abs(distance) < influence * 0.8) {
                const Vec3d normal = render::GlobalDistanceFieldNormal(data, position, clipmap);
                const double cosine =
                    normal.x * surface.x + normal.y * surface.y + normal.z * surface.z;
                wrongNormals += cosine >= 0.98 ? 0u : 1u;
            }
        }

        // page의 경계에서는 GPU가 이웃 page를 고를 수 있다.
        const uint32 limit = GlobalFieldSampleCount / 100;
        if (wrongClipmaps + wrongDistances + wrongNearest + wrongMips + wrongNormals +
                wrongCoverage !=
            0) {
            printf("    %s: of %u samples (%u inside) clipmap %u, distance %u, nearest %u, mip %u, "
                   "normal %u, coverage %u differ\n",
                   step_, GlobalFieldSampleCount, inside, wrongClipmaps, wrongDistances,
                   wrongNearest, wrongMips, wrongNormals, wrongCoverage);
        }

        Check(inside * 2 > GlobalFieldSampleCount, "most samples are inside the clipmaps");
        Check(wrongClipmaps * 10 <= limit, "the sampled clipmap equals the CPU choice");
        Check(wrongDistances <= limit, "the sampled distance equals the CPU sample");
        Check(wrongNearest <= limit, "the nearest surface equals the CPU sample");
        Check(wrongMips <= limit, "the sampled mip equals the CPU sample");
        Check(wrongNormals <= limit, "the normal equals the CPU normal");
        Check(wrongCoverage <= limit, "the coverage equals the CPU coverage");
    }

    static bool IsWithin(double expected, float actual, double tolerance) noexcept {
        // NaN도 틀린 값이다.
        return math::IsFinite(actual) &&
               math::Abs(expected - static_cast<double>(actual)) <= tolerance;
    }

    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& set_;
    const char* backend_;
    const char* step_ = "warm-up";
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    SelfTestMaterial material_;
    Array<render::RenderHandle> retired_;
    Array<render::RenderHandle> textures_;
    GlobalDistanceFieldComparer comparer_;
    DistanceFieldTraceProbe traces_;
    Array<ShaderFloat4> inputs_;
    Array<ShaderFloat4> results_;
    render::RenderHandle output_;
    render::RenderHandle sceneColor_;
    uint32 failures_ = 0;
    uint32 frame_ = 0;
    bool ok_ = true;
    bool samples_ = false;
    bool traced_ = false;
    bool image_ = false;
};

render::RenderInstanceId FieldInstanceId(uint32 index) noexcept {
    return render::RenderInstanceId{SlotHandle{index, 1}};
}

render::RenderInstanceTransform MoveInstance(uint32 index, const Mat4d& localToWorld) noexcept {
    render::RenderInstanceTransform transform;
    transform.id = FieldInstanceId(index);
    transform.localToWorld = localToWorld;
    transform.actorWorldPosition = localToWorld.GetTranslation();
    return transform;
}

void SetFieldLayout(render::GlobalDistanceFieldSettings& global) noexcept {
    global.resolution = 84;
    global.clipmapExtent = 300.0f;
    global.clipmaps = 3;
    global.staggeredUpdates = false;
}

// 시각화한 구의 윤곽을 해석한 원과 견준다. 경계의 둘레는 넓힌 표면과 확대 필터가 번지므로 세지
// 않는다.
void CheckVisualizedSphere(GlobalFieldBench& bench, Span<const uint8> image, int32 side,
                           double cameraDistance) noexcept {
    constexpr double Inside = 36.0;
    constexpr double Outside = 52.0;
    uint32 covered = 0;
    uint32 dark = 0;
    uint32 lit = 0;
    for (int32 index = 0; index < side * side; ++index) {
        // 화각 90도라 화면 끝의 기울기가 1이다.
        const double x = (index % side + 0.5) / side * 2.0 - 1.0;
        const double y = (index / side + 0.5) / side * 2.0 - 1.0;
        const double squared = x * x + y * y;
        const double nearest = cameraDistance * math::Sqrt(squared / (1.0 + squared));
        uint16 texel[4];
        platform::MemoryCopy(texel, image.Data() + static_cast<usize>(index) * sizeof(texel),
                             sizeof(texel));
        const float brightness = platform::PlatformMath::HalfToFloat(texel[0]) +
                                 platform::PlatformMath::HalfToFloat(texel[1]) +
                                 platform::PlatformMath::HalfToFloat(texel[2]);
        if (nearest < Inside) {
            ++covered;
            dark += brightness > 0.01f ? 0u : 1u;
        } else if (nearest > Outside) {
            // NaN도 틀린 값이다.
            lit += math::Abs(brightness) < 1.0e-4f ? 0u : 1u;
        }
    }

    if (dark + lit != 0) {
        printf("    %u of %u pixels inside are dark, %u outside are lit\n", dark, covered, lit);
    }

    bench.Check(covered > 1000 && dark == 0 && lit == 0,
                "the visualization draws the outline of the sphere");
}

// 구 하나만 있는 장면을 두 시각화로 그린다.
void RunVisualization(GlobalFieldBench& bench, Span<const UniquePtr<FieldMesh>> meshes,
                      Allocator& allocator) noexcept {
    constexpr int32 Side = 256;
    constexpr double CameraDistance = 200.0;
    constexpr uint32 Visualized = 9;
    const Vec3d center(-150.0, 0.0, 0.0);
    // 메시에는 정점 버퍼가 없으므로 그리지 않는 거리에 둔다. 거리장은 그리는 거리와 상관없다.
    render::RenderInstanceAdd add = FieldInstance(Visualized, 0, Mat4d::Translation(center));
    add.desc.minDrawDistance = 100000.0;
    render::RenderMeshAdd meshAdd;
    meshAdd.id = FieldMeshId(0);
    meshAdd.desc = meshes[0]->desc;
    const render::RenderMaterialAdd materialAdd = bench.MaterialAdd();
    bench.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    bench.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
    SetFieldLayout(bench.settings.distanceFields.global);
    bench.settings.distanceFields.keepScene = true;
    bench.settings.distanceFields.visualizeMonochrome = true;
    bench.SetViewSize(Side);
    // 광원이 없는 장면의 조명 방향에서 구를 본다.
    const double offset = CameraDistance * math::Sqrt(0.5);
    bench.view.cameraLocation = center + Vec3d(offset, 0.0, offset);
    bench.view.cameraRotation = Rotator<double>(-45.0, 180.0, 0.0);

    Array<uint8> plain(allocator);
    Array<uint8> image(allocator);
    // 메시가 객체보다 먼저 온다. 올릴 brick이 없는 첫 프레임에도 전역 거리장이 atlas를 읽는다.
    bench.view.distanceFieldVisualization = render::DistanceFieldVisualization::Global;
    if (!bench.DrawImage("a mesh without objects", image)) {
        return;
    }

    bench.view.distanceFieldVisualization = render::DistanceFieldVisualization::None;
    bench.changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    // mip이 모두 올라올 때까지 그린다.
    if (!bench.Render(render::RenderMeshDistanceFieldMips + 1) ||
        !bench.DrawImage("no visualization", plain)) {
        return;
    }

    const struct {
        render::DistanceFieldVisualization visualization;
        const char* step;
    } cases[] = {{render::DistanceFieldVisualization::Global, "global visualization"},
                 {render::DistanceFieldVisualization::Mesh, "mesh visualization"}};
    for (const auto& at : cases) {
        bench.view.distanceFieldVisualization = at.visualization;
        if (!bench.DrawImage(at.step, image)) {
            return;
        }

        CheckVisualizedSphere(bench, image.View(), Side, CameraDistance);
    }

    bench.view.distanceFieldVisualization = render::DistanceFieldVisualization::None;
    if (bench.DrawImage("visualization off", image)) {
        bench.Check(image.Size() == plain.Size() &&
                        platform::MemoryEquals(image.Data(), plain.Data(), plain.Size()),
                    "the scene color is untouched without the visualization");
    }
}

// 카메라는 +X를 보고 객체는 모두 그 뒤에 있다(그리지 않는 메시다).
void RunSteps(GlobalFieldBench& bench, Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    constexpr uint32 MovingSphere = 3;
    constexpr uint32 MovingTwoSided = 7;
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Quatd other = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1);
    const auto at = [](double x, double y, double z) noexcept {
        return Mat4d::Translation(Vec3d(x, y, z));
    };
    render::RenderInstanceAdd firstAdds[] = {
        FieldInstance(0, 0, at(-150.0, 0.0, 0.0)),
        FieldInstance(1, 1, MakeRotation(turn) * at(-200.0, 120.0, 30.0)),
        FieldInstance(2, 1,
                      Mat4d::Scale(Vec3d(2.0, 0.5, 3.0)) * MakeRotation(other) *
                          at(-420.0, -260.0, 60.0)),
        FieldInstance(MovingSphere, 0, at(-130.0, -110.0, -60.0)),
        // 어느 clipmap에도 없는 객체다. 다른 것이 모두 없어져도 장면에 거리장 객체가 남는다.
        FieldInstance(4, 0, at(-1200000.0, 800000.0, 4000.0))};
    firstAdds[MovingSphere].desc.flags |= render::RenderInstanceMovable;
    render::RenderMeshAdd meshAdds[GlobalFieldMeshCount];
    for (uint32 index = 0; index < GlobalFieldMeshCount; ++index) {
        meshAdds[index].id = FieldMeshId(index);
        meshAdds[index].desc = meshes[index]->desc;
    }

    // mip이 모두 올라올 때까지 전역 거리장 없이 그린다.
    render::GlobalDistanceFieldSettings& global = bench.settings.distanceFields.global;
    bench.settings.distanceFields.keepScene = true;
    SetFieldLayout(global);
    const render::RenderMaterialAdd materialAdd = bench.MaterialAdd();
    bench.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    bench.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, GlobalFieldFirstMeshes);
    bench.changes.adds = firstAdds;
    if (!bench.Render(render::RenderMeshDistanceFieldMips + 1)) {
        return;
    }

    bench.Check(bench.State() == nullptr && bench.Handles().pageAtlas.IsNull(),
                "no view has a global distance field without a request");

    global.keep = true;
    bench.Step("full build", 1);
    bench.Check(bench.Comparer().UsedPages() > 0, "the build allocates pages");
    bench.Check(bench.Handles().pageObjects.IsNull(),
                "a view that does not use Radia has no object grid");

    // 격자를 켜면 처음부터 다시 만든다. 뒤의 단계가 모두 격자도 견준다.
    global.keepObjectGrid = true;
    bench.Step("object grid", 1);
    bench.Check(!bench.Handles().pageObjects.IsNull(), "the object grid exists on request");

    bench.view.cameraLocation = Vec3d(110.0, 60.0, -30.0);
    bench.Step("camera move", 1);

    render::RenderInstanceTransform moved = MoveInstance(MovingSphere, at(-160.0, -60.0, -20.0));
    bench.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    bench.Step("moving object", 1);

    const render::RenderInstanceId removed = FieldInstanceId(1);
    const render::RenderInstanceAdd staticAdd =
        FieldInstance(6, 0, Mat4d::Scale(Vec3d(0.6, 0.6, 0.6)) * at(-60.0, 150.0, -90.0));
    bench.changes.removes = Span<const render::RenderInstanceId>(&removed, 1);
    bench.changes.adds = Span<const render::RenderInstanceAdd>(&staticAdd, 1);
    bench.Step("static changes", 1);

    render::RenderInstanceAdd twoSidedAdds[] = {
        FieldInstance(5, GlobalFieldTwoSidedMesh, at(-120.0, -30.0, 110.0)),
        FieldInstance(MovingTwoSided, GlobalFieldTwoSidedMesh,
                      MakeRotation(turn) * at(-150.0, 230.0, -140.0))};
    twoSidedAdds[1].desc.flags |= render::RenderInstanceMovable;
    bench.changes.adds = twoSidedAdds;
    bench.Step("two-sided meshes", 1);

    // 가까운 clipmap은 전체가, 먼 것은 일부가 새로 드러난다.
    bench.view.cameraLocation = Vec3d(1300.0, -200.0, 90.0);
    bench.Step("camera jump", 1);
    bench.view.cameraLocation = Vec3d(60.0, 20.0, 0.0);
    bench.Step("camera return", 1);

    // 가장 먼 clipmap도 여덟 프레임에 한 번은 갱신한다.
    global.staggeredUpdates = true;
    bench.view.cameraLocation = Vec3d(150.0, 90.0, 60.0);
    moved = MoveInstance(MovingSphere, at(-210.0, 40.0, -110.0));
    bench.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    bench.Step("staggered updates", 8);

    // mip은 프레임마다 하나씩 올라오고, 고운 mip에서는 가까운 clipmap 둘만 다시 합친다.
    global.staggeredUpdates = false;
    const render::RenderInstanceAdd lateAdd =
        FieldInstance(8, GlobalFieldLateMesh, at(-30.0, -160.0, 20.0));
    bench.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds + GlobalFieldLateMesh, 1);
    bench.changes.adds = Span<const render::RenderInstanceAdd>(&lateAdd, 1);
    bench.Step("late mesh", render::RenderMeshDistanceFieldMips + 2, 2);
    bench.Check(bench.Streaming().ResidentMips(bench.Streaming().AssetOf(GlobalFieldLateMesh)) ==
                    render::RenderMeshDistanceFieldMips,
                "the late mesh is resident");

    global.separateStatic = false;
    bench.Step("one layer", 1);
    moved = MoveInstance(MovingSphere, at(-90.0, 90.0, 80.0));
    bench.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    bench.Step("moving object in one layer", 1);

    global.separateStatic = true;
    bench.Step("two layers again", 1);
    const render::RenderInstanceId all[] = {
        FieldInstanceId(0), FieldInstanceId(2), FieldInstanceId(MovingSphere),
        FieldInstanceId(5), FieldInstanceId(6), FieldInstanceId(MovingTwoSided),
        FieldInstanceId(8)};
    bench.changes.removes = all;
    bench.Step("empty clipmaps", 1);
    bench.Check(bench.Comparer().UsedPages() == 0, "every page returns to the free list");
    global.keepObjectGrid = false;
    bench.Step("no object grid", 1);
    bench.Check(bench.Handles().pageObjects.IsNull(), "the object grid is released");

    bench.settings.distanceFields.enabled = false;
    if (bench.Render(1)) {
        const render::GlobalDistanceFieldHandles handles = bench.Handles();
        bench.Check(bench.State() == nullptr && handles.pageAtlas.IsNull() &&
                        handles.pageTable.IsNull(),
                    "disabled distance fields keep no global distance field");
    }
}

// 지형이 드는 장면이다(37.5s절 7). 지형만 있는 장면에서 시작해 메시, 이동, 구멍, 두께, 끄기를
// 견준다. 카메라는 +X를 보고 지형은 그 뒤에 있다.
void RunTerrainSteps(GlobalFieldBench& bench, const FieldTerrain& terrain,
                     Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    constexpr uint32 MovingSphere = 2;
    const auto at = [](double x, double y, double z) noexcept {
        return Mat4d::Translation(Vec3d(x, y, z));
    };
    const auto terrainId = [](uint32 index) noexcept {
        return render::RenderTerrainId{SlotHandle{index, 1}};
    };
    const render::RenderTextureRef heightmap =
        bench.AddTexture(FieldTerrain::TextureDesc(), terrain.heights.View());
    const render::RenderTextureRef holes =
        bench.AddTexture(FieldTerrain::TextureDesc(), terrain.holes.View());
    bench.terrainImages = terrain.Images();
    render::GlobalDistanceFieldSettings& global = bench.settings.distanceFields.global;
    SetFieldLayout(global);
    global.keep = true;
    const Mat4d placement = at(-600.0, -140.0, -60.0);
    const render::RenderTerrainAdd adds[] = {
        {terrainId(0), FieldTerrain::Component(0, placement, heightmap)},
        {terrainId(1), FieldTerrain::Component(1, placement, heightmap)}};
    const render::RenderMaterialAdd materialAdd = bench.MaterialAdd();
    bench.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    bench.changes.terrainAdds = adds;
    // 텍스처가 준비된 것은 다음 프레임이 안다.
    bench.Step("terrain only", 2);
    bench.Check(bench.Comparer().UsedPages() > 0, "terrain allocates pages without meshes");
    global.keepObjectGrid = true;
    bench.Step("terrain in the object grid", 1);

    render::RenderMeshAdd meshAdds[2];
    meshAdds[0].id = FieldMeshId(0);
    meshAdds[0].desc = meshes[0]->desc;
    meshAdds[1].id = FieldMeshId(GlobalFieldTwoSidedMesh);
    meshAdds[1].desc = meshes[GlobalFieldTwoSidedMesh]->desc;
    render::RenderInstanceAdd instanceAdds[] = {
        FieldInstance(0, 0, at(-200.0, 20.0, -40.0)),
        FieldInstance(1, GlobalFieldTwoSidedMesh, at(-300.0, 70.0, -10.0)),
        FieldInstance(MovingSphere, 0, at(-430.0, -40.0, -30.0))};
    instanceAdds[MovingSphere].desc.flags |= render::RenderInstanceMovable;
    bench.changes.meshAdds = meshAdds;
    bench.changes.adds = instanceAdds;
    bench.Step("terrain and meshes", render::RenderMeshDistanceFieldMips + 2);

    render::RenderInstanceTransform moved = MoveInstance(MovingSphere, at(-380.0, 30.0, -70.0));
    bench.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    bench.Step("moving object over terrain", 1);
    bench.view.cameraLocation = Vec3d(60.0, -90.0, 40.0);
    bench.Step("camera move over terrain", 1);

    render::RenderTerrainUpdate updates[] = {{adds[0].id, adds[0].desc},
                                             {adds[1].id, adds[1].desc}};
    FieldTerrain::AddHoles(updates[0].desc, holes);
    bench.changes.terrainUpdates = Span<const render::RenderTerrainUpdate>(updates, 1);
    bench.Step("terrain holes", 2);

    const Mat4d turned =
        MakeRotation(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()) * at(-560.0, -300.0, -20.0);
    updates[1].desc = FieldTerrain::Component(1, turned, heightmap);
    bench.changes.terrainUpdates = Span<const render::RenderTerrainUpdate>(updates + 1, 1);
    bench.Step("moved terrain", 1);

    // 한 지형은 거리장만, 다른 지형은 카드만 쓴다(RDD168). 카드만 쓰는 지형도 객체 격자에 든다.
    updates[0].desc.affectDynamicIndirectLighting = false;
    updates[1].desc.affectDistanceFieldLighting = false;
    bench.changes.terrainUpdates = updates;
    bench.Step("terrain only in the field or only with a card", 1);
    updates[0].desc.affectDistanceFieldLighting = false;
    updates[0].desc.affectDynamicIndirectLighting = true;
    bench.changes.terrainUpdates = updates;
    bench.Step("terrain only with cards", 1);
    updates[0].desc.affectDistanceFieldLighting = true;
    updates[1].desc.affectDistanceFieldLighting = true;
    bench.changes.terrainUpdates = updates;
    bench.Step("terrain in the field and with cards again", 1);

    // 영향 반경보다 얇은 껍질과 두꺼운 껍질이다.
    global.terrainThickness = 2.0f;
    bench.Step("thin terrain", 1);
    global.terrainThickness = 8.0f;
    bench.Step("thick terrain", 1);
    global.terrainThickness = render::GlobalDistanceFieldSettings{}.terrainThickness;
    global.separateStatic = false;
    bench.Step("terrain in one layer", 1);
    global.separateStatic = true;
    global.terrain = false;
    bench.Step("terrain disabled", 1);
    global.terrain = true;
    bench.Step("terrain enabled again", 2);

    const render::RenderInstanceId instances[] = {FieldInstanceId(0), FieldInstanceId(1),
                                                  FieldInstanceId(MovingSphere)};
    bench.changes.removes = instances;
    bench.Step("meshes removed over terrain", 1);
    bench.Check(bench.Comparer().UsedPages() > 0, "the terrain keeps its pages");
    const render::RenderTerrainId terrains[] = {terrainId(0), terrainId(1)};
    bench.changes.terrainRemoves = terrains;
    bench.Step("terrain removed", 1);
    bench.Check(bench.Comparer().UsedPages() == 0, "the terrain returns its pages");
}

uint32 RunTerrainChecks(const char* name, graphics::Device& device, Allocator& allocator,
                        render::ShaderSet& set, Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    FieldTerrain terrain(allocator);
    char label[64];
    snprintf(label, sizeof(label), "%s terrain", name);
    auto bench = UniquePtr<GlobalFieldBench>::TryMake(allocator, device, allocator, set, meshes,
                                                      static_cast<const char*>(label));
    if (!bench || !terrain.Build()) {
        printf("  [FAIL] %s global distance field: out of memory\n", label);
        return 1;
    }

    if (bench.Value()->Open(shaders::Host())) {
        RunTerrainSteps(*bench.Value(), terrain, meshes);
    }

    return bench.Value()->Close();
}

uint32 RunVisualizationChecks(const char* name, graphics::Device& device, Allocator& allocator,
                              Span<const UniquePtr<FieldMesh>> meshes) noexcept {
    CookedBenchShaders cooked(allocator, device);
    char label[64];
    snprintf(label, sizeof(label), "%s global distance field", name);
    const CookedBenchShaders::State state = cooked.Open(label);
    if (state != CookedBenchShaders::State::Ready) {
        return state == CookedBenchShaders::State::Failed ? 1u : 0u;
    }

    auto bench = UniquePtr<GlobalFieldBench>::TryMake(allocator, device, allocator, cooked.Engine(),
                                                      meshes, name);
    if (!bench) {
        printf("  [FAIL] %s: out of memory\n", label);
        return 1;
    }

    if (bench.Value()->Open(cooked.Host(), cooked.Project())) {
        RunVisualization(*bench.Value(), meshes, allocator);
    }

    return bench.Value()->Close();
}

} // namespace

uint32 RunGlobalDistanceFieldChecks(const char* name, graphics::Device& device,
                                    Allocator& allocator) noexcept {
    if (!render::DistanceFieldCapsOf(device).global) {
        printf("  [NOT RUN] %s global distance field: the device cannot read R8 3D textures "
               "through writable views\n",
               name);
        const bool allowed = device.Info().backend == graphics::Backend::OpenGL ||
                             device.Info().backend == graphics::Backend::D3D11;
        if (!allowed) {
            printf("  [FAIL] %s: every backend but OpenGL and D3D11 supports the global distance "
                   "field\n",
                   name);
        }

        return allowed ? 0u : 1u;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s global distance field: the active engine shader set is ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    constexpr FieldShape Shapes[GlobalFieldMeshCount] = {FieldShape::Sphere, FieldShape::Box,
                                                         FieldShape::Box, FieldShape::Sphere};
    UniquePtr<FieldMesh> meshes[GlobalFieldMeshCount];
    for (uint32 index = 0; index < GlobalFieldMeshCount; ++index) {
        auto made = UniquePtr<FieldMesh>::TryMake(allocator, allocator);
        if (!made || !made.Value()->Build(Shapes[index], index == GlobalFieldTwoSidedMesh)) {
            printf("  [FAIL] %s global distance field: the test distance fields are built\n", name);
            return 1;
        }

        meshes[index] = Move(made.Value());
    }

    const Span<const UniquePtr<FieldMesh>> meshSpan(meshes, GlobalFieldMeshCount);
    auto bench =
        UniquePtr<GlobalFieldBench>::TryMake(allocator, device, allocator, *set, meshSpan, name);
    if (!bench) {
        printf("  [FAIL] %s global distance field: out of memory\n", name);
        return 1;
    }

    if (bench.Value()->Open(shaders::Host())) {
        RunSteps(*bench.Value(), meshSpan);
    }

    uint32 failures = bench.Value()->Close();
    bench.Value().Reset();
    failures += RunTerrainChecks(name, device, allocator, *set, meshSpan);
    failures += RunVisualizationChecks(name, device, allocator, meshSpan);
    if (device.ValidationErrorCount() != validationBefore) {
        ++failures;
        printf("  [FAIL] %s global distance field: validation errors were reported\n", name);
    }

    return failures;
}

} // namespace sandbox
