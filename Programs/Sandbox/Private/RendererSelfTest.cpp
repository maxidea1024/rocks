#include "RendererSelfTest.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Task/WorkerScheduler.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 렌더러 RS0a2d self-test 1부(Docs/Design/Renderer 22.9.2절 RS0a2d1)다. 렌더 lane 없이 렌더러 GPU
// 경로만 본다: 장치에 메시 버퍼를 만들어 handle 표에 잇고, Renderer::ApplyFrame →
// RendererGpu::UploadScene·AddDepthPrepass → 그래프 실행 → 깊이 readback을 CPU 광선 교차 깊이(view
// z, cm)와 대조한다. CPU 참조는 구현과 같은 view 행렬로 광선을 만든다 — 투영·view 행렬 자체는
// RenderView 단위 시험이 보고, 여기서는 GPU 경로(double-float 위치·GPU Scene
// 항목·셰이더·컬·viewport)를 본다.
namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s renderer: %s\n", backendName, what);
    }
}

// 큰 월드 카메라 위치다(2^30 cm 밖 — float 하나는 128 cm 간격이라 double-float 하위값이 크다).
constexpr double CameraX = 1073741824.5;
// view z 비교 허용 오차(cm)다(float 래스터 보간 — double-float 하위값을 빠뜨리면 0.5 cm 어긋난다).
constexpr double ViewDepthTolerance = 0.05;
constexpr uint32 NoHit = 0xFFFF'FFFFu;

enum class Shape : uint8 {
    Cube,
    Plane
};

struct TestInstance {
    Shape shape = Shape::Cube;
    Mat4d localToWorld;
    // CPU 참조에 넣는가(Pending 메시 인스턴스는 GPU가 건너뛰므로 넣지 않는다).
    bool drawn = true;
};

struct MeshBuffers {
    render::RenderHandle vertices;
    render::RenderHandle indices;
    uint32 indexCount = 0;
};

Result<render::RenderHandle> MakeBuffer(graphics::Device& device,
                                        render::RenderHandleTable& handles,
                                        graphics::BufferUsage usage,
                                        Span<const uint8> bytes) noexcept {
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = usage;
    auto buffer = device.CreateBuffer(desc, bytes);
    auto handle = handles.Reserve(render::RenderResourceKind::Buffer);
    if (!buffer || !handle || !handles.BindBuffer(handle.Value(), buffer.Value())) {
        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

Result<MeshBuffers> MakeMesh(graphics::Device& device, render::RenderHandleTable& handles,
                             render::BuiltinMesh mesh) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(mesh);
    auto vertices =
        MakeBuffer(device, handles, graphics::BufferUsage::Vertex,
                   Span<const uint8>(reinterpret_cast<const uint8*>(data.vertices.Data()),
                                     data.vertices.Size() * sizeof(render::BuiltinVertex)));
    auto indices = MakeBuffer(device, handles, graphics::BufferUsage::Index,
                              Span<const uint8>(reinterpret_cast<const uint8*>(data.indices.Data()),
                                                data.indices.Size() * sizeof(uint16)));
    if (!vertices || !indices) {
        return Result<MeshBuffers>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<MeshBuffers>::Success(
        MeshBuffers{vertices.Value(), indices.Value(), static_cast<uint32>(data.indices.Size())});
}

// lane 없는 회수 경로다(RenderHandle.h — BeginRetire → 장치 Retire, GPU 완료 뒤 Remove).
void BeginRetireHandle(graphics::Device& device, render::RenderHandleTable& handles,
                       render::RenderHandle handle,
                       Array<render::RenderHandle>& removals) noexcept {
    auto retired = handles.BeginRetire(handle);
    Check(retired.IsOk() && !retired.Value().deferred, "handles retire without leases");
    if (retired) {
        render::ReleaseRetiredResource(device, handle, retired.Value());
        (void)removals.TryPushBack(handle);
    }
}

// 맞은 면 번호의 수다(cube 면 여섯 — 축 × 부호, Plane은 0).
constexpr uint32 FacesPerInstance = 6;

// 광선(local)과 local 모양의 교차 t다(없으면 음수). Cube는 [-50, 50]^3, Plane은 z = 0의 [-50,
// 50]^2이고 앞면(+Z 쪽에서 보이는 면 — 감김 반시계)만 본다. face에 맞은 면 번호(축 × 2 + 부호)를
// 둔다.
double IntersectLocal(Shape shape, const Vec3d& origin, const Vec3d& direction,
                      uint32& face) noexcept {
    face = 0;
    constexpr double Half = 50.0;
    if (shape == Shape::Plane) {
        if (!(direction.z < 0.0)) {
            return -1.0;
        }

        const double t = -origin.z / direction.z;
        const Vec3d hit = origin + direction * t;
        return math::Abs(hit.x) <= Half && math::Abs(hit.y) <= Half ? t : -1.0;
    }

    double nearT = -1e300;
    double farT = 1e300;
    uint32 nearFace = 0;
    const double o[3] = {origin.x, origin.y, origin.z};
    const double d[3] = {direction.x, direction.y, direction.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (math::Abs(d[axis]) < 1e-300) {
            if (o[axis] < -Half || o[axis] > Half) {
                return -1.0;
            }

            continue;
        }

        double t0 = (-Half - o[axis]) / d[axis];
        double t1 = (Half - o[axis]) / d[axis];
        uint32 entryFace = static_cast<uint32>(axis) * 2 + 1;
        if (t0 > t1) {
            const double swap = t0;
            t0 = t1;
            t1 = swap;
            entryFace = static_cast<uint32>(axis) * 2;
        }

        if (t0 > nearT) {
            nearT = t0;
            nearFace = entryFace;
        }

        farT = t1 < farT ? t1 : farT;
    }

    face = nearFace;
    return nearT <= farT && nearT > 0.0 ? nearT : -1.0;
}

// 버퍼 픽셀마다 CPU 참조 view z(cm, 맞지 않으면 0)와 맞은 면 번호(인스턴스 × 6 + 면)다. view 사각형
// 밖은 NoHit다. 경계 판정은 면 단위다(직교 view는 픽셀 하나가 수십 cm라 면 경계 픽셀이 이웃 면의
// 평면 깊이를 받는다).
void ReferenceDepth(const render::RenderView& view, Span<const TestInstance> instances,
                    Array<double>& viewZ, Array<uint32>& hitIds) noexcept {
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            hitIds[pixel] = NoHit;
            viewZ[pixel] = 0.0;
            const int32 rx = x - view.viewRectMin.x;
            const int32 ry = y - view.viewRectMin.y;
            if (rx < 0 || ry < 0 || rx >= view.renderSize.x || ry >= view.renderSize.y) {
                continue;
            }

            const double ndcX = (rx + 0.5) / view.renderSize.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (ry + 0.5) / view.renderSize.y * 2.0;
            const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
            const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
            const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w,
                                 nearClip.z / nearClip.w);
            const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w,
                                midClip.z / midClip.w);
            const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
            const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
            double bestT = 1e300;
            uint32 best = NoHit;
            for (usize index = 0; index < instances.Size(); ++index) {
                if (!instances[index].drawn) {
                    continue;
                }

                const Mat4d relative = instances[index].localToWorld * toCameraRelative;
                const Mat4d inverse = relative.TryInverse().Value();
                uint32 face = 0;
                const double t =
                    IntersectLocal(instances[index].shape, inverse.TransformPoint(origin),
                                   inverse.TransformVector(direction), face);
                if (t > 0.0 && t < bestT) {
                    bestT = t;
                    best = static_cast<uint32>(index) * FacesPerInstance + face;
                }
            }

            hitIds[pixel] = best;
            if (best != NoHit) {
                viewZ[pixel] =
                    view.translatedWorldToView.TransformPoint(origin + direction * bestT).z;
            }
        }
    }
}

// 깊이 버퍼 값(NDC z)을 view z로 되돌린다(행 벡터 clip = (x, y, z, 1)·M에서 z = (M32 − d·M33) /
// (d·M23 − M22)).
double ViewZOfDepth(const Mat4d& viewToClip, double depth) noexcept {
    return (viewToClip.At(3, 2) - depth * viewToClip.At(3, 3)) /
           (depth * viewToClip.At(2, 3) - viewToClip.At(2, 2));
}

// 경계(이웃 8 픽셀의 맞은 면이 다름)를 빼고 view z를 대조한다. 어긋난 픽셀 수다.
uint32 CompareDepth(const char* label, const render::RenderView& view, Span<const float> gpu,
                    const Array<double>& reference, const Array<uint32>& hitIds,
                    uint32& compared) noexcept {
    uint32 mismatches = 0;
    const int32 width = view.bufferSize.x;
    for (int32 y = 1; y + 1 < view.bufferSize.y; ++y) {
        for (int32 x = 1; x + 1 < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            bool interior = true;
            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior &&
                               hitIds[static_cast<usize>(y + dy) * width + x + dx] == hitIds[pixel];
                }
            }

            if (!interior) {
                continue;
            }

            ++compared;
            const double depth = gpu[pixel];
            const bool same =
                hitIds[pixel] == NoHit
                    ? depth == 0.0
                    : depth > 0.0 && math::Abs(ViewZOfDepth(view.viewToClip, depth) -
                                               reference[pixel]) <= ViewDepthTolerance;
            if (!same) {
                if (mismatches < 4) {
                    printf("    %s (%d, %d): depth %.9g (view z %.6f), expected view z %.6f "
                           "(face %u)\n",
                           label, x, y, depth,
                           depth > 0.0 ? ViewZOfDepth(view.viewToClip, depth) : 0.0,
                           reference[pixel], hitIds[pixel]);
                }

                ++mismatches;
            }
        }
    }

    return mismatches;
}

render::RenderInstanceDesc InstanceDesc(render::RenderMeshId mesh,
                                        const Mat4d& localToWorld) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    return desc;
}

Mat4d Place(const Vec3d& scale, const Rotator<double>& rotation, const Vec3d& offset) noexcept {
    return Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) *
           Mat4d::Translation(Vec3d(CameraX, 0.0, 0.0) + offset);
}

// 실행한 그래프의 export 깊이를 읽어 장면의 view마다 CPU 참조와 대조한다.
void CheckSceneDepth(graphics::Device& device, Allocator& allocator,
                     render::RenderHandleTable& handles, Span<const render::RenderView> views,
                     Span<const render::RenderHandle> exported, Span<const TestInstance> instances,
                     const char* frameLabel) noexcept {
    static const char* const Labels[] = {"perspective", "orthographic", "view rectangle"};
    for (usize index = 0; index < views.Size() && index < exported.Size(); ++index) {
        const render::RenderView& view = views[index];
        const usize pixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
        auto texture = handles.Texture(exported[index]);
        Array<uint8> bytes(allocator);
        Array<double> reference(allocator);
        Array<uint32> hitIds(allocator);
        const bool read = texture && bytes.TryResize(pixels * sizeof(float)) &&
                          reference.TryResize(pixels) && hitIds.TryResize(pixels) &&
                          device.ReadTexture(texture.Value(), 0, 0, bytes.View()).IsOk();
        Check(read, "the scene depth reads back");
        if (!read) {
            continue;
        }

        ReferenceDepth(view, instances, reference, hitIds);
        uint32 compared = 0;
        const uint32 mismatches =
            CompareDepth(index < 3 ? Labels[index] : "view", view,
                         Span<const float>(reinterpret_cast<const float*>(bytes.Data()), pixels),
                         reference, hitIds, compared);
        if (mismatches != 0) {
            printf("    %s: %u mismatched pixels\n", frameLabel, mismatches);
        }

        Check(mismatches == 0, "the depth prepass matches the CPU ray view depth");
        Check(compared > pixels / 2, "most pixels are compared");
    }
}

} // namespace

uint32 RunRendererChecks(const char* name, graphics::Device& device,
                         Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> removals(allocator);
    {
        render::GraphResourcePool pool(allocator, device);
        FrameArena arena(allocator);
        render::PipelineCache cache(allocator, device);
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        render::Renderer renderer(allocator, desc);
        render::RendererGpu gpu(allocator, renderer);
        Check(gpu.Open(*set, shaders::Host().SharedConstantSlots()).IsOk(),
              "the depth prepass shaders and maps are found in the engine shader set");
        auto cube = MakeMesh(device, handles, render::BuiltinMesh::Cube);
        auto plane = MakeMesh(device, handles, render::BuiltinMesh::Plane);
        // Pending 메시: 정점 handle을 예약만 한다(그 메시의 그리기는 건너뛰고 Warning이다).
        auto pending = handles.Reserve(render::RenderResourceKind::Buffer);
        Check(cube && plane && pending, "builtin mesh buffers are created");
        if (!cube || !plane || !pending) {
            Array<render::RenderHandle> retired(allocator);
            gpu.Close(device, retired);
            return failures;
        }

        // 메시 desc(위치 stream location 0, stride 36 — BuiltinVertex): Cube, Plane, Pending Cube.
        const MeshBuffers buffers[3] = {
            cube.Value(), plane.Value(),
            MeshBuffers{pending.Value(), cube.Value().indices, cube.Value().indexCount}};
        render::RenderVertexStreamDesc streams[3];
        render::RenderMeshSection sections[3];
        render::RenderMeshAdd meshAdds[3];
        for (uint32 index = 0; index < 3; ++index) {
            streams[index].buffer = render::RenderBufferRef{buffers[index].vertices.slot};
            streams[index].stride = sizeof(render::BuiltinVertex);
            sections[index] = render::RenderMeshSection{0, buffers[index].indexCount};
            render::RenderMeshDesc& mesh = meshAdds[index].desc;
            meshAdds[index].id = render::RenderMeshId{SlotHandle{index, 1}};
            mesh.streams = Span<const render::RenderVertexStreamDesc>(&streams[index], 1);
            mesh.indices.buffer = render::RenderBufferRef{buffers[index].indices.slot};
            mesh.sections = Span<const render::RenderMeshSection>(&sections[index], 1);
            mesh.bounds.extent = index == 1 ? Vec3d(50.0, 50.0, 0.0) : Vec3d(50.0, 50.0, 50.0);
            mesh.bounds.sphereRadius = index == 1 ? 70.72 : 86.61;
        }

        // 장면 A: 회전·비균일 cube, 음수 행렬식 cube(Front 컬 묶음), 카메라 쪽·반대쪽 Plane,
        // Pending 메시 cube. 장면 B(같은 그래프): cube 하나.
        TestInstance sceneA[] = {
            {Shape::Cube,
             Place(Vec3d(1.0, 0.5, 1.5), Rotator<double>(20.0, 30.0, 0.0), Vec3d(400.0, 0.0, 0.0))},
            {Shape::Cube, Place(Vec3d(-1.0, 1.0, 1.0), Rotator<double>(0.0, 10.0, 25.0),
                                Vec3d(600.0, -180.0, 90.0))},
            {Shape::Plane, Place(Vec3d(1.5, 1.5, 1.0), Rotator<double>(90.0, 0.0, 0.0),
                                 Vec3d(500.0, 200.0, -120.0))},
            {Shape::Plane, Place(Vec3d(1.5, 1.5, 1.0), Rotator<double>(-90.0, 0.0, 0.0),
                                 Vec3d(500.0, -220.0, -140.0))},
            {Shape::Cube, Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(), Vec3d(300.0, 0.0, 150.0)),
             false}};
        const TestInstance sceneB[] = {
            {Shape::Cube, Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 45.0, 0.0),
                                Vec3d(500.0, 100.0, 0.0))}};
        constexpr uint32 SceneACount = 5;
        render::RenderInstanceAdd addsA[SceneACount];
        for (uint32 index = 0; index < SceneACount; ++index) {
            const uint32 mesh = index == 4 ? 2 : (sceneA[index].shape == Shape::Cube ? 0 : 1);
            addsA[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
            addsA[index].desc = InstanceDesc(meshAdds[mesh].id, sceneA[index].localToWorld);
        }

        const render::RenderInstanceAdd addsB[] = {
            {render::RenderInstanceId{SlotHandle{0, 1}},
             InstanceDesc(meshAdds[0].id, sceneB[0].localToWorld)}};

        // view: 원근 64², 직교 64², 원근 view 사각형(버퍼 80×72 안의 (8, 5)부터 64²).
        render::ViewDesc views[3];
        for (uint32 index = 0; index < 3; ++index) {
            views[index].id = render::ViewId{SlotHandle{index, 1}};
            views[index].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
            views[index].renderSize = IntVec2(64, 64);
            views[index].bufferSize = IntVec2(64, 64);
        }

        views[1].projection = render::ViewProjection::Orthographic;
        views[1].orthoWidth = 1600.0;
        views[1].orthoFarPlane = 5000.0;
        views[2].bufferSize = IntVec2(80, 72);
        views[2].viewRectMin = IntVec2(8, 5);

        const render::RenderSceneId idA{1, 1, 0};
        const render::RenderSceneId idB{1, 2, 0};
        for (uint64 frame = 1; frame <= 2; ++frame) {
            render::RendererFramePacket packetA;
            packetA.scene = idA;
            packetA.views = views;
            render::RendererFramePacket packetB;
            packetB.scene = idB;
            packetB.views = Span<const render::ViewDesc>(views, 1);
            render::RenderInstanceTransform moved[1];
            if (frame == 1) {
                packetA.changes.meshAdds = meshAdds;
                packetA.changes.adds = addsA;
                packetB.changes.adds = addsB;
            } else {
                // 프레임 2: cube 0을 옮긴다(GPU Scene 재업로드·이전 변환 갱신).
                sceneA[0].localToWorld =
                    Place(Vec3d(1.0, 0.5, 1.5), Rotator<double>(20.0, 50.0, 0.0),
                          Vec3d(450.0, 40.0, -20.0));
                moved[0] = {render::RenderInstanceId{SlotHandle{0, 1}}, sceneA[0].localToWorld,
                            sceneA[0].localToWorld.GetTranslation(), false};
                packetA.changes.transforms = moved;
            }

            render::RenderGraphDesc graphDesc;
            graphDesc.device = &device;
            graphDesc.handles = &handles;
            graphDesc.pool = &pool;
            graphDesc.arena = &arena;
            graphDesc.frame = frame;
            render::RenderHandle exportedA[3];
            render::RenderHandle exportedB[1];
            // 같은 lane 프레임에 장면 둘: A를 적용·기록한 뒤 B를 적용·기록하고 한 그래프로
            // 실행한다.
            bool ok = true;
            Array<render::RenderView> recordedA(allocator);
            Array<render::RenderView> recordedB(allocator);
            {
                render::RenderGraph graph(graphDesc);
                Array<render::RendererDepthOutput> outputs(allocator);
                ok = renderer.ApplyFrame(packetA, frame).IsOk() &&
                     gpu.UploadScene(device, handles, idA).IsOk() &&
                     gpu.AddDepthPrepass(device, handles, graph, cache, idA, outputs).IsOk() &&
                     outputs.Size() == 3;
                Check(ok, "scene A applies, uploads and adds the depth prepass for three views");
                for (const render::RenderViewResult& view : renderer.Views()) {
                    (void)recordedA.TryPushBack(view.view);
                }

                // 한 묶음 이상이 instanceListOffset ≠ 0이다(cube Back, cube Front, Plane Back).
                Check(!renderer.Views().IsEmpty() && renderer.Views()[0].batches.Size() >= 3,
                      "the perspective view has at least three draw batches");
                ok = ok && renderer.ApplyFrame(packetB, frame).IsOk() &&
                     gpu.UploadScene(device, handles, idB).IsOk() &&
                     gpu.AddDepthPrepass(device, handles, graph, cache, idB, outputs).IsOk() &&
                     outputs.Size() == 4;
                Check(ok, "scene B applies and draws into the same graph");
                for (const render::RenderViewResult& view : renderer.Views()) {
                    (void)recordedB.TryPushBack(view.view);
                }

                for (usize index = 0; ok && index < outputs.Size(); ++index) {
                    auto handle = graph.ExportTexture(outputs[index].depth);
                    ok = handle.IsOk();
                    (index < 3 ? exportedA[index] : exportedB[index - 3]) =
                        ok ? handle.Value() : render::RenderHandle{};
                }

                auto executed =
                    ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
                Check(executed.IsOk(), "the depth prepass graph executes");
                if (!executed && ok) {
                    printf("    graph error: %.*s\n",
                           static_cast<int>(graph.LastError().ByteCount()),
                           graph.LastError().Data());
                }

                ok = executed.IsOk();
            }

            Check(device.WaitIdle().IsOk(), "the device finishes the frame");
            if (ok) {
                // 기록 때 담은 view로 대조한다(실행 뒤 Renderer의 view 결과는 장면 B 것이다).
                const char* label = frame == 1 ? "frame 1" : "frame 2 (moved cube)";
                CheckSceneDepth(device, allocator, handles, recordedA.View(),
                                Span<const render::RenderHandle>(exportedA, 3),
                                Span<const TestInstance>(sceneA, SceneACount), label);
                CheckSceneDepth(device, allocator, handles, recordedB.View(),
                                Span<const render::RenderHandle>(exportedB, 1),
                                Span<const TestInstance>(sceneB, 1), label);
            }

            for (const render::RenderHandle handle : exportedA) {
                if (!handle.IsNull()) {
                    BeginRetireHandle(device, handles, handle, removals);
                }
            }

            for (const render::RenderHandle handle : exportedB) {
                if (!handle.IsNull()) {
                    BeginRetireHandle(device, handles, handle, removals);
                }
            }

            (void)arena.Reset();
        }

        // 정리: GPU Scene 버퍼 handle은 RendererGpu가 돌려주고 여기서 회수한다.
        Array<render::RenderHandle> retired(allocator);
        gpu.Close(device, retired);
        Check(retired.Size() == 2, "both scene GPU Scene buffer handles are handed back");
        for (const render::RenderHandle handle : retired) {
            BeginRetireHandle(device, handles, handle, removals);
        }

        for (const MeshBuffers& mesh : buffers) {
            if (mesh.vertices == pending.Value()) {
                (void)handles.MarkFailed(mesh.vertices, ErrorCode::Cancelled);
            }

            BeginRetireHandle(device, handles, mesh.vertices, removals);
        }

        BeginRetireHandle(device, handles, cube.Value().indices, removals);
        BeginRetireHandle(device, handles, plane.Value().indices, removals);
        Check(device.WaitIdle().IsOk(), "the device drains the renderer resources");
        for (const render::RenderHandle handle : removals) {
            Check(handles.Remove(handle).IsOk(),
                  "retired handles are removed after GPU completion");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the renderer closes");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
