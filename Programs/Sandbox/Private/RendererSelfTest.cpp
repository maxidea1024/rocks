#include "RendererSelfTest.h"
#include "SceneVelocityReadback.h"
#include "SandboxShaders.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderBufferUpload.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/OcclusionCull.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VoxelConeTracing.h>
#include <Shared/VelocityLayout.h>
#include <Task/WorkerScheduler.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 렌더러 RS0a2d self-test다(Docs/Design/Renderer 22.9.2절). 렌더 lane 없이 렌더러 GPU 경로만 본다:
// 장치에 메시 버퍼를 만들어 handle 표에 잇고, Renderer::ApplyFrame → RendererGpu::UploadScene·
// AddScenePasses → 그래프 실행 → readback을 CPU 광선 교차와 대조한다. CPU 참조는 구현과 같은 view
// 행렬로 광선을 만든다 — 투영·view 행렬 자체는 RenderView 단위 시험이 보고, 여기서는 GPU
// 경로(double-float 위치·GPU Scene 항목·셰이더·컬·viewport)를 본다.
//   1부(RS0a2d1): depth prepass 깊이를 광선 교차 깊이(view z, cm)와 대조한다.
//   3부(RS0a2d3): view마다 HZB 두 피라미드를 읽어 mip 0은 깊이 readback, mip k는 GPU mip k − 1에서
//   만든 CPU 참조(표본 규칙·fp16 올림)와 대조하고, 직전 HZB handle(PreviousHzb·retired)을 본다.
//   2부(RS0a2d2): velocity를 광선 교차점의 이전 위치 투영과 대조한다(원근·직교, 이동 값·부호,
//   가려진 이동, teleport, 카메라 뒤에서 들어옴(±2), 이동 다음 프레임, 카메라 이동, 처음·cut
//   프레임, Immediate·Deferred 그래프).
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
        MakeBuffer(device, handles, graphics::BufferUsage::Vertex | render::MeshBufferReadUsage,
                   Span<const uint8>(reinterpret_cast<const uint8*>(data.vertices.Data()),
                                     data.vertices.Size() * sizeof(render::BuiltinVertex)));
    // 메시 버퍼는 compute raw 읽기 용도를 갖는다(Renderer 36.5절 VC2a — voxel화가 읽는다).
    auto indices =
        MakeBuffer(device, handles, graphics::BufferUsage::Index | render::MeshBufferReadUsage,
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
// 평면 깊이를 받는다). points가 있으면 맞은 점(translated world)을 둔다.
void ReferenceDepth(const render::RenderView& view, Span<const TestInstance> instances,
                    Array<double>& viewZ, Array<uint32>& hitIds,
                    Array<Vec3d>* points = nullptr) noexcept {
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
                const Vec3d hit = origin + direction * bestT;
                viewZ[pixel] = view.translatedWorldToView.TransformPoint(hit).z;
                if (points != nullptr) {
                    (*points)[pixel] = hit;
                }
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

// velocity 비교 허용 오차(viewport UV)다(half 반올림은 0.1 크기에서 약 5e-5 — float 보간 여유를
// 둔다). 깊이 비는 half의 상대 정밀도(약 5e-4)가 넘게 둔다.
constexpr double VelocityTolerance = 1e-3;
constexpr double DepthRatioTolerance = 2e-3;
// 2부 장면 C의 view 수다(원근, 직교).
constexpr uint32 VelocityViewCount = 2;

// translated world 점의 viewport UV다(y 아래 방향, w 아래 한계 — VelocityEncoding.rsh와 같은 식).
Vec2d ViewportUv(const Mat4d& translatedWorldToClip, const Vec3d& point) noexcept {
    const Vec4d clip =
        translatedWorldToClip.TransformVector4(Vec4d(point.x, point.y, point.z, 1.0));
    const double w = math::Max(clip.w, static_cast<double>(render::RendererVelocityMinClipW));
    return Vec2d(clip.x / w * 0.5 + 0.5, clip.y / w * -0.5 + 0.5);
}

// velocity 대조 한 번(view 하나)의 판정이다.
struct VelocityTally {
    uint32 compared = 0;
    uint32 written = 0;
    uint32 mismatches = 0;
    // cube 0 표본의 GPU x 성분 합과 수다(부호 확인).
    double cube0SumX = 0.0;
    uint32 cube0Samples = 0;
    // 기대 깊이 비의 가장 큰 크기다(깊이 이동이 시험에 있는지 본다).
    double largestDepthRatio = 0.0;
};

// translated world 점의 device Z다(w 아래 한계 — VelocityEncoding.rsh와 같은 식).
double DeviceDepth(const Mat4d& translatedWorldToClip, const Vec3d& position) noexcept {
    const Vec4d clip =
        translatedWorldToClip.TransformVector4(Vec4d(position.x, position.y, position.z, 1.0));
    return clip.z / math::Max(clip.w, static_cast<double>(render::RendererVelocityMinClipW));
}

// velocity readback(화면 이동 half 둘)을 CPU 참조와 대조한다. 참조: 맞은 면의 인스턴스가 moving이면
// 맞은 점(현재 view의 translated world)을 local로 되돌려 previous 변환으로 옮기고 이전 view의
// 카메라 기준으로 이전 view 행렬로 투영한 UV − 맞은 점의 현재 UV(성분마다 ±2로 자름), 아니면 표지
// (65504, 0)다. 경계(이웃 8 픽셀의 맞은 면이 다름)는 뺀다. depth(깊이 비·화소 표시 half 둘 —
// 형식에 없으면 빈다)는 이전 device Z ÷ 현재 device Z − 1과 표시 0이다(54.1절 5).
VelocityTally CompareVelocity(const char* label, const render::RenderView& view,
                              const render::RenderView& previousView, Span<const uint16> gpu,
                              Span<const uint16> depth, Span<const TestInstance> instances,
                              Span<const Mat4d> previous, Span<const bool> moving,
                              const Array<uint32>& hitIds, const Array<Vec3d>& points) noexcept {
    VelocityTally tally;
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const Mat4d toPreviousCameraRelative = Mat4d::Translation(-previousView.cameraLocation);
    const double limit = render::RendererVelocityMaxMagnitude;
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

            ++tally.compared;
            const double gx = Float16::FromBits(gpu[pixel * 2]).ToFloat();
            const double gy = Float16::FromBits(gpu[pixel * 2 + 1]).ToFloat();
            const uint32 instance =
                hitIds[pixel] == NoHit ? NoHit : hitIds[pixel] / FacesPerInstance;
            bool same = false;
            double ex = render::RendererVelocityNotWrittenMarker;
            double ey = 0.0;
            double ez = 0.0;
            if (instance != NoHit && moving[instance]) {
                const Mat4d current = instances[instance].localToWorld * toCameraRelative;
                const Mat4d before = previous[instance] * toPreviousCameraRelative;
                const Vec3d local = current.TryInverse().Value().TransformPoint(points[pixel]);
                const Vec2d velocity =
                    ViewportUv(previousView.translatedWorldToClip, before.TransformPoint(local)) -
                    ViewportUv(view.translatedWorldToClip, points[pixel]);
                ex = math::Clamp(velocity.x, -limit, limit);
                ey = math::Clamp(velocity.y, -limit, limit);
                same = math::Abs(gx - ex) <= VelocityTolerance &&
                       math::Abs(gy - ey) <= VelocityTolerance;
                const double previousDepth =
                    DeviceDepth(previousView.translatedWorldToClip, before.TransformPoint(local));
                ez = math::Clamp(
                    previousDepth / DeviceDepth(view.translatedWorldToClip, points[pixel]) - 1.0,
                    -static_cast<double>(render::VelocityMaxDepthRatio),
                    static_cast<double>(render::VelocityMaxDepthRatio));
                ++tally.written;
                if (instance == 0) {
                    tally.cube0SumX += gx;
                    ++tally.cube0Samples;
                }
            } else {
                same = gx == render::RendererVelocityNotWrittenMarker && gy == 0.0;
            }

            if (!depth.IsEmpty()) {
                const double gz = Float16::FromBits(depth[pixel * 2]).ToFloat();
                const double flags = Float16::FromBits(depth[pixel * 2 + 1]).ToFloat();
                const bool depthSame =
                    math::Abs(gz - ez) <= DepthRatioTolerance * (1.0 + math::Abs(ez)) &&
                    flags == 0.0;
                if (!depthSame && tally.mismatches < 4) {
                    printf("    %s (%d, %d): depth ratio %.6f, expected %.6f, flags %.1f\n", label,
                           x, y, gz, ez, flags);
                }

                same = same && depthSame;
                tally.largestDepthRatio = math::Max(tally.largestDepthRatio, math::Abs(ez));
            }

            if (!same) {
                if (tally.mismatches < 4) {
                    printf("    %s (%d, %d): velocity (%.6f, %.6f), expected (%.6f, %.6f) "
                           "(face %u)\n",
                           label, x, y, gx, gy, ex, ey, hitIds[pixel]);
                }

                ++tally.mismatches;
            }
        }
    }

    return tally;
}

// self-test 머티리얼이다(Renderer 23.4절 — section 판정이 Draw여야 그린다). Unlit·Opaque·단면이고
// 상수·텍스처가 없다. RS0a pass(위치 전용 depth·velocity·HZB)는 머티리얼 셰이더를 쓰지 않으므로
// 묶음 판정 hook은 늘 Complete다. 형식 id는 이 self-test 안에서만 쓰는 이름이다.
constexpr StringView SelfTestMaterialFormat = "SANDBOX_SELF_TEST";
constexpr render::RenderMaterialId SelfTestMaterialId{SlotHandle{0, 1}};
constexpr render::RenderMaterialId SelfTestSectionMaterials[1] = {SelfTestMaterialId};

struct SelfTestMaterial {
    explicit SelfTestMaterial(Allocator& allocator) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator) {
        material::MaterialShaderTraits traits(allocator);
        traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
        ready = artifacts.TryEmplaceBack(allocator).IsOk() &&
                material::WriteMaterialShaderTraits(traits, artifacts[0].traits).IsOk() &&
                formatArtifacts.TryEmplaceBack(allocator).IsOk() &&
                formatArtifacts[0].formatId.TryAppend(SelfTestMaterialFormat).IsOk();
        (void)shader::SetShaderFormatFactsId(context.format, SelfTestMaterialFormat);
        context.bundleState = [](void*, uint64,
                                 const material::MaterialShaderTraitsFixed&) noexcept {
            return render::MaterialBundleState::Complete;
        };
    }

    render::RenderMaterialAdd Add() const noexcept {
        render::RenderMaterialAdd add;
        add.id = SelfTestMaterialId;
        add.desc.parameters = parameters.View();
        add.desc.artifacts = artifacts.View();
        add.desc.formatArtifacts = formatArtifacts.View();
        return add;
    }

    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    render::RendererMaterialContext context;
    bool ready = false;
};

render::RenderInstanceDesc InstanceDesc(render::RenderMeshId mesh,
                                        const Mat4d& localToWorld) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    desc.sectionMaterials = SelfTestSectionMaterials;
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

// HZB 표본 좌표 둘이다(22.9.1절 — BuildHzb.rsf와 같은 식, 끝은 제외).
void HzbTaps(int32 id, int32 begin, int32 end, int32& first, int32& second) noexcept {
    const int32 upper = end - 2 > begin ? end - 2 : begin;
    const int32 doubled = id * 2 + begin;
    first = doubled < begin ? begin : (doubled > upper ? upper : doubled);
    second = first + 1 < end - 1 ? first + 1 : end - 1;
}

// x 이하의 가장 큰 fp16 값이다(음이 아닌 x — BuildHzb.rsf RoundDownF16).
float RoundDownF16(float value) noexcept {
    Float16 half = Float16::FromFloat(value);
    if (half.bits != 0 && half.ToFloat() > value) {
        half = Float16::FromBits(static_cast<uint16>(half.bits - 1));
    }

    return half.ToFloat();
}

// x 이상의 가장 작은 fp16 값이다(음이 아닌 x — BuildHzb.rsf RoundUpF16).
float RoundUpF16(float value) noexcept {
    Float16 half = Float16::FromFloat(value);
    if (half.ToFloat() < value) {
        half = Float16::FromBits(static_cast<uint16>(half.bits + 1));
    }

    return half.ToFloat();
}

// 3부(RS0a2d3): view마다 마지막 export HZB 두 피라미드를 읽어 CPU 참조와 정확히 대조한다. mip 0은
// 깊이 readback의 view 사각형에서 최솟값을 RoundDownF16, 최댓값을 RoundUpF16한 값(형식과 무관),
// mip k는 GPU mip k − 1 readback의 최솟값·최댓값이다.
void CheckSceneHzb(graphics::Device& device, Allocator& allocator,
                   render::RenderHandleTable& handles, const render::RendererGpu& gpu,
                   render::RenderSceneId scene, Span<const render::RenderView> views,
                   Span<const render::RenderHandle> exportedDepth,
                   const char* frameLabel) noexcept {
    const bool half = gpu.HzbPixelFormat() == graphics::PixelFormat::R16Float;
    Check(half || gpu.HzbPixelFormat() == graphics::PixelFormat::R32Float,
          "the HZB format is R16Float or R32Float");
    const usize texelBytes = half ? sizeof(uint16) : sizeof(float);
    for (usize index = 0; index < views.Size() && index < exportedDepth.Size(); ++index) {
        const render::RenderView& view = views[index];
        const render::RendererHzbHandles hzb = gpu.LatestHzb(scene, view.id);
        Check(!hzb.IsNull() && hzb.size == render::HzbSizeFor(view.renderSize),
              "every view exports an HZB of the UE size");
        auto depthTexture = handles.Texture(exportedDepth[index]);
        auto furthestTexture = handles.Texture(hzb.furthest);
        auto closestTexture = handles.Texture(hzb.closest);
        const usize depthPixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
        Array<float> depth(allocator);
        const bool depthRead = !hzb.IsNull() && depthTexture && furthestTexture && closestTexture &&
                               depth.TryResize(depthPixels) &&
                               device
                                   .ReadTexture(depthTexture.Value(), 0, 0,
                                                Span<uint8>(reinterpret_cast<uint8*>(depth.Data()),
                                                            depthPixels * sizeof(float)))
                                   .IsOk();
        Check(depthRead, "the scene depth and HZB handles read back");
        if (!depthRead) {
            continue;
        }

        Array<float> previousFurthest(allocator);
        Array<float> previousClosest(allocator);
        Array<float> furthest(allocator);
        Array<float> closest(allocator);
        Array<uint8> bytes(allocator);
        uint32 mismatches = 0;
        const uint32 mips = render::HzbMipCountFor(hzb.size);
        int32 sourceWidth = 0;
        for (uint32 mip = 0; mip < mips; ++mip) {
            const uint32 width = graphics::MipExtent(static_cast<uint32>(hzb.size.x), mip);
            const uint32 height = graphics::MipExtent(static_cast<uint32>(hzb.size.y), mip);
            const usize texels = static_cast<usize>(width) * height;
            const bool read = furthest.TryResize(texels) && closest.TryResize(texels) &&
                              bytes.TryResize(texels * texelBytes);
            Check(read, "HZB readback buffers are allocated");
            if (!read) {
                break;
            }

            // 두 피라미드의 mip을 float로 읽는다(R16Float는 fp16 비트를 펼친다).
            Array<float>* const targets[] = {&furthest, &closest};
            const graphics::TextureHandle textures[] = {furthestTexture.Value(),
                                                        closestTexture.Value()};
            bool readBack = true;
            for (uint32 pyramid = 0; pyramid < 2 && readBack; ++pyramid) {
                readBack = device.ReadTexture(textures[pyramid], mip, 0, bytes.View()).IsOk();
                for (usize texel = 0; readBack && texel < texels; ++texel) {
                    float value = 0.0f;
                    if (half) {
                        uint16 bits = 0;
                        memcpy(&bits, bytes.Data() + texel * sizeof(uint16), sizeof(uint16));
                        value = Float16::FromBits(bits).ToFloat();
                    } else {
                        memcpy(&value, bytes.Data() + texel * sizeof(float), sizeof(float));
                    }

                    (*targets[pyramid])[texel] = value;
                }
            }

            Check(readBack, "every HZB mip reads back");
            if (!readBack) {
                break;
            }

            // 원본: mip 0은 깊이의 view 사각형, mip k는 GPU mip k − 1 전체다.
            const int32 beginX = mip == 0 ? view.viewRectMin.x : 0;
            const int32 beginY = mip == 0 ? view.viewRectMin.y : 0;
            const int32 endX = mip == 0 ? view.viewRectMin.x + view.renderSize.x
                                        : static_cast<int32>(graphics::MipExtent(
                                              static_cast<uint32>(hzb.size.x), mip - 1));
            const int32 endY = mip == 0 ? view.viewRectMin.y + view.renderSize.y
                                        : static_cast<int32>(graphics::MipExtent(
                                              static_cast<uint32>(hzb.size.y), mip - 1));
            const int32 stride = mip == 0 ? view.bufferSize.x : sourceWidth;
            for (uint32 y = 0; y < height; ++y) {
                for (uint32 x = 0; x < width; ++x) {
                    int32 x0 = 0;
                    int32 x1 = 0;
                    int32 y0 = 0;
                    int32 y1 = 0;
                    HzbTaps(static_cast<int32>(x), beginX, endX, x0, x1);
                    HzbTaps(static_cast<int32>(y), beginY, endY, y0, y1);
                    const usize taps[] = {
                        static_cast<usize>(y0) * stride + x0, static_cast<usize>(y0) * stride + x1,
                        static_cast<usize>(y1) * stride + x0, static_cast<usize>(y1) * stride + x1};
                    float minimum = 0.0f;
                    float maximum = 0.0f;
                    for (usize tap = 0; tap < 4; ++tap) {
                        const float far = mip == 0 ? depth[taps[tap]] : previousFurthest[taps[tap]];
                        const float near = mip == 0 ? depth[taps[tap]] : previousClosest[taps[tap]];
                        minimum = tap == 0 || far < minimum ? far : minimum;
                        maximum = tap == 0 || near > maximum ? near : maximum;
                    }

                    const usize texel = static_cast<usize>(y) * width + x;
                    bool same = true;
                    if (mip == 0) {
                        same = furthest[texel] == RoundDownF16(minimum) &&
                               closest[texel] == RoundUpF16(maximum);
                    } else {
                        same = furthest[texel] == minimum && closest[texel] == maximum;
                    }

                    if (!same) {
                        if (mismatches < 4) {
                            printf("    %s view %u HZB mip %u (%u, %u): furthest %.9g closest "
                                   "%.9g, source min %.9g max %.9g\n",
                                   frameLabel, static_cast<uint32>(index), mip, x, y,
                                   furthest[texel], closest[texel], minimum, maximum);
                        }

                        ++mismatches;
                    }
                }
            }

            // 다음 mip의 원본은 GPU가 쓴 이 mip이다.
            const bool kept =
                previousFurthest.TryResize(texels) && previousClosest.TryResize(texels);
            Check(kept, "HZB mip copies are allocated");
            if (!kept) {
                break;
            }

            for (usize texel = 0; texel < texels; ++texel) {
                previousFurthest[texel] = furthest[texel];
                previousClosest[texel] = closest[texel];
            }

            sourceWidth = static_cast<int32>(width);
        }

        if (mismatches != 0) {
            printf("    %s: %u mismatched HZB texels\n", frameLabel, mismatches);
        }

        Check(mismatches == 0, "every HZB mip matches the CPU reduction of the depth");
    }
}

// 2부 실행에 쓰는 렌더러 객체 묶음이다.
struct VelocityBench {
    graphics::Device* device = nullptr;
    Allocator* allocator = nullptr;
    render::RenderHandleTable* handles = nullptr;
    render::GraphResourcePool* pool = nullptr;
    FrameArena* arena = nullptr;
    render::PipelineCache* cache = nullptr;
    render::Renderer* renderer = nullptr;
    render::RendererGpu* gpu = nullptr;
    Array<render::RenderHandle>* removals = nullptr;
};

// 2부 프레임 하나의 입력이다.
struct VelocityFrame {
    uint64 frame = 0;
    // 그래프 모드다(Immediate는 합치지 않아 velocity pass가 순수 읽기 전용 깊이 render pass로
    // 그린다, Deferred는 깊이 쓰기 구간에 합친 상태로 그린다 — RenderBase 8절 개정 73).
    render::GraphMode mode = render::GraphMode::Deferred;
    // view마다 velocity 출력이 있어야 하는가다(처음·cut이면 없다).
    bool expectVelocity = true;
    const char* label = "";
};

// 2부 프레임 하나의 결과다: view마다 판정과 기록 때의 view(다음 프레임의 이전 view)다.
struct VelocityResult {
    VelocityTally tallies[VelocityViewCount];
    render::RenderView views[VelocityViewCount];
    bool recorded = false;
};

// 장면 C를 적용·기록·실행하고 view마다 velocity를 대조한다. previousViews는 직전 프레임에 기록한
// view다(없으면 recorded가 거짓인 결과 — 대조할 velocity가 없는 처음 프레임).
VelocityResult RunVelocityFrame(VelocityBench& bench, const render::RendererFramePacket& packet,
                                const VelocityFrame& input, Span<const TestInstance> instances,
                                Span<const Mat4d> previous, Span<const bool> moving,
                                const VelocityResult& previousFrame) noexcept {
    VelocityResult result;
    render::RenderGraphDesc graphDesc;
    graphDesc.device = bench.device;
    graphDesc.handles = bench.handles;
    graphDesc.pool = bench.pool;
    graphDesc.arena = bench.arena;
    graphDesc.frame = input.frame;
    graphDesc.mode = input.mode;
    render::RenderHandle exported[VelocityViewCount * 2];
    Array<render::RenderHandle> retired(*bench.allocator);
    bool ok = false;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(*bench.allocator);
        ok = bench.renderer->ApplyFrame(packet, input.frame).IsOk() &&
             bench.gpu->UploadScene(*bench.device, *bench.handles, packet.scene).IsOk() &&
             bench.gpu
                 ->AddScenePasses(*bench.device, *bench.handles, graph, *bench.cache, packet.scene,
                                  outputs, retired)
                 .IsOk() &&
             outputs.Size() == VelocityViewCount;
        Check(ok, "the velocity scene applies, uploads and adds its scene passes");
        for (usize index = 0; ok && index < VelocityViewCount; ++index) {
            result.views[index] = bench.renderer->Views()[index].view;
            Check(outputs[index].velocity.IsNull() == !input.expectVelocity,
                  input.expectVelocity ? "a continuing view has a velocity output"
                                       : "a first or cut frame has no velocity output");
            auto depth = graph.ExportTexture(outputs[index].depth);
            ok = depth.IsOk();
            exported[index * 2] = ok ? depth.Value() : render::RenderHandle{};
            if (ok && !outputs[index].velocity.IsNull()) {
                auto velocity = graph.ExportTexture(outputs[index].velocity);
                ok = velocity.IsOk();
                exported[index * 2 + 1] = ok ? velocity.Value() : render::RenderHandle{};
            }
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the velocity graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(bench.device->WaitIdle().IsOk(), "the device finishes the velocity frame");
    result.recorded = ok;
    static const char* const ViewLabels[VelocityViewCount] = {"perspective", "orthographic"};
    for (uint32 index = 0; ok && index < VelocityViewCount; ++index) {
        const render::RenderHandle velocityHandle = exported[index * 2 + 1];
        if (velocityHandle.IsNull()) {
            continue;
        }

        const render::RenderView& view = result.views[index];
        const render::RenderView& previousView =
            previousFrame.recorded ? previousFrame.views[index] : view;
        const usize pixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
        Array<uint8> motion(*bench.allocator);
        Array<uint8> depth(*bench.allocator);
        Array<double> viewZ(*bench.allocator);
        Array<uint32> hitIds(*bench.allocator);
        Array<Vec3d> points(*bench.allocator);
        const bool read = viewZ.TryResize(pixels) && hitIds.TryResize(pixels) &&
                          points.TryResize(pixels) &&
                          ::sandbox::ReadSceneVelocity(*bench.device, *bench.handles,
                                                       velocityHandle, pixels, motion, &depth);
        Check(read, "the scene velocity reads back");
        if (!read) {
            continue;
        }

        ReferenceDepth(view, instances, viewZ, hitIds, &points);
        VelocityTally& tally = result.tallies[index];
        const auto halfsOf = [](const Array<uint8>& bytes) noexcept {
            return Span<const uint16>(reinterpret_cast<const uint16*>(bytes.Data()),
                                      bytes.Size() / sizeof(uint16));
        };
        tally = CompareVelocity(ViewLabels[index], view, previousView, halfsOf(motion),
                                halfsOf(depth), instances, previous, moving, hitIds, points);
        if (tally.mismatches != 0) {
            printf("    %s %s: %u mismatched velocity pixels\n", input.label, ViewLabels[index],
                   tally.mismatches);
        }

        Check(tally.mismatches == 0, "the velocity matches the CPU previous-position projection");
        Check(tally.compared > pixels / 2, "most velocity pixels are compared");
    }

    for (const render::RenderHandle handle : exported) {
        if (!handle.IsNull()) {
            BeginRetireHandle(*bench.device, *bench.handles, handle, *bench.removals);
        }
    }

    // 직전 HZB handle은 그래프를 실행한 뒤 회수한다.
    for (const render::RenderHandle handle : retired) {
        BeginRetireHandle(*bench.device, *bench.handles, handle, *bench.removals);
    }

    (void)bench.arena->Reset();
    return result;
}

// 2부(RS0a2d2): 장면 C를 원근·직교 view 둘로 프레임 다섯 번 그린다.
//   C1 처음: velocity 출력 없음.
//   C2(Immediate 그래프 — 순수 읽기 전용 깊이 render pass): cube 0이 +Y(화면 오른쪽)·+Z로
//       움직이고(원근 x 합 음수 — 이전 − 현재), cube 2는 teleport(표지), cube 3은 Plane 뒤에서
//       움직이며(깊이 시험으로 표지), 음수 scale cube 4는 카메라 뒤에서 앞으로 들어온다(원근은 이전
//       clip w ≤ 0 → ±2로 잘림, 직교는 깊이 이동이라 0 — Front 컬 묶음).
//   C3 이동 다음 프레임(갱신 없음): 이전 = 현재 — 전부 표지, 원근 velocity 묶음 없음.
//   C4 카메라 이동(큰 월드 하위값·yaw)과 cube 0 이동: 참조는 이전 view 행렬·이전 카메라로 투영한다.
//   C5 cut: cube 0이 움직여도 velocity 출력 없음.
void RunVelocityChecks(VelocityBench& bench, render::RenderMeshId cubeMesh,
                       render::RenderMeshId planeMesh, const render::ViewDesc& perspective,
                       const render::ViewDesc& orthographic) noexcept {
    constexpr uint32 Count = 5;
    TestInstance scene[Count] = {
        {Shape::Cube,
         Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 20.0, 0.0), Vec3d(500.0, -60.0, 0.0))},
        {Shape::Plane,
         Place(Vec3d(4.0, 4.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(800.0, 0.0, 0.0))},
        {Shape::Cube, Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(450.0, 120.0, -40.0))},
        {Shape::Cube, Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(), Vec3d(1000.0, 0.0, 0.0))},
        {Shape::Cube,
         Place(Vec3d(-1.0, 1.0, 1.0), Rotator<double>(), Vec3d(-300.0, 150.0, 120.0))}};
    Mat4d previous[Count];
    bool moving[Count] = {};
    render::RenderInstanceAdd adds[Count];
    for (uint32 index = 0; index < Count; ++index) {
        adds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        adds[index].desc = InstanceDesc(scene[index].shape == Shape::Cube ? cubeMesh : planeMesh,
                                        scene[index].localToWorld);
        previous[index] = scene[index].localToWorld;
    }

    render::ViewDesc views[VelocityViewCount] = {perspective, orthographic};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{1, 3, 0};
    packet.views = views;
    const Span<const TestInstance> instances(scene, Count);
    const Span<const Mat4d> before(previous, Count);
    const Span<const bool> movingRows(moving, Count);
    const auto settle = [&]() noexcept {
        for (uint32 index = 0; index < Count; ++index) {
            previous[index] = scene[index].localToWorld;
            moving[index] = false;
        }
    };

    // C1(처음).
    packet.changes.adds = adds;
    const VelocityResult c1 =
        RunVelocityFrame(bench, packet, {4, render::GraphMode::Deferred, false, "C1 first"},
                         instances, before, movingRows, VelocityResult{});

    // C2: 이동·teleport·가려진 이동·카메라 뒤에서 들어옴(Immediate 그래프).
    packet.changes = render::SceneChangeList{};
    scene[0].localToWorld =
        Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 20.0, 0.0), Vec3d(500.0, -40.0, 10.0));
    scene[2].localToWorld =
        Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(450.0, 140.0, -40.0));
    scene[3].localToWorld =
        Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(), Vec3d(1000.0, 30.0, 0.0));
    scene[4].localToWorld =
        Place(Vec3d(-1.0, 1.0, 1.0), Rotator<double>(), Vec3d(600.0, 150.0, 120.0));
    render::RenderInstanceTransform moves[4];
    const uint32 moved[4] = {0, 2, 3, 4};
    for (uint32 index = 0; index < 4; ++index) {
        const uint32 row = moved[index];
        moves[index] = {adds[row].id, scene[row].localToWorld,
                        scene[row].localToWorld.GetTranslation(), row == 2};
    }

    moving[0] = true;
    moving[3] = true;
    moving[4] = true;
    packet.changes.transforms = moves;
    const VelocityResult c2 =
        RunVelocityFrame(bench, packet, {5, render::GraphMode::Immediate, true, "C2 moved"},
                         instances, before, movingRows, c1);
    Check(c2.tallies[0].cube0Samples > 0 && c2.tallies[0].cube0SumX < 0.0,
          "a cube moving to the screen right has negative velocity x (previous - current)");
    Check(c2.tallies[0].written > c2.tallies[0].cube0Samples,
          "the cube entering from behind the camera writes clamped velocity");
    Check(::sandbox::SceneVelocityPixelBytes(*bench.device) == 2 * sizeof(uint16) ||
              c2.tallies[0].largestDepthRatio > 1.0,
          "the moves cover a large device depth ratio");
    settle();

    // C3: 갱신 없음 — 이동 다음 프레임은 이전 = 현재다.
    packet.changes = render::SceneChangeList{};
    const VelocityResult c3 =
        RunVelocityFrame(bench, packet, {6, render::GraphMode::Deferred, true, "C3 settled"},
                         instances, before, movingRows, c2);
    Check(c3.tallies[0].written == 0 && c3.tallies[1].written == 0,
          "the frame after a move writes no velocity");

    // C4: 카메라 이동(큰 월드 하위값·yaw)과 cube 0 이동.
    for (render::ViewDesc& view : views) {
        view.cameraLocation = view.cameraLocation + Vec3d(12.25, 37.75, -8.5);
        view.cameraRotation = Rotator<double>(0.0, 3.0, 0.0);
    }

    scene[0].localToWorld =
        Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 25.0, 0.0), Vec3d(500.0, -20.0, 0.0));
    render::RenderInstanceTransform cameraMove[1] = {
        {adds[0].id, scene[0].localToWorld, scene[0].localToWorld.GetTranslation(), false}};
    moving[0] = true;
    packet.changes.transforms = cameraMove;
    const VelocityResult c4 =
        RunVelocityFrame(bench, packet, {7, render::GraphMode::Deferred, true, "C4 camera"},
                         instances, before, movingRows, c3);
    Check(c4.tallies[0].cube0Samples > 0, "the moving cube is sampled after the camera moves");
    settle();

    // C5: cut.
    for (render::ViewDesc& view : views) {
        view.cut = true;
    }

    scene[0].localToWorld =
        Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 25.0, 0.0), Vec3d(500.0, 0.0, 10.0));
    render::RenderInstanceTransform cutMove[1] = {
        {adds[0].id, scene[0].localToWorld, scene[0].localToWorld.GetTranslation(), false}};
    packet.changes.transforms = cutMove;
    (void)RunVelocityFrame(bench, packet, {8, render::GraphMode::Deferred, false, "C5 cut"},
                           instances, before, movingRows, c4);
}

} // namespace

// ---------------------------------------------------------------------------------------------
// 4부(RS4c — Renderer 27.8절): HZB occlusion 시퀀스
// ---------------------------------------------------------------------------------------------

// occlusion 장면: 벽(Plane) 뒤 cube 격자와 벽 옆 cube다. 인스턴스 번호 = 장면 행이다.
constexpr uint32 OcclusionWall = 0;
constexpr uint32 OcclusionGridSide = 4;
constexpr uint32 OcclusionGridCount = OcclusionGridSide * OcclusionGridSide;
constexpr uint32 OcclusionInstanceCount = 1 + OcclusionGridCount + 2;
constexpr uint32 OcclusionViewCount = 3;
// CPU ray 참조로 이만큼 이상 보이는 인스턴스는 제출되어야 한다(1–2 픽셀은 CPU double·GPU fp32
// 래스터 경계 차이라 뺀다).
constexpr uint32 OcclusionMinVisiblePixels = 3;
// 판정 경계 후보를 빼는 bounds 상대 흔들기다(GPU float·CPU double 차이).
constexpr double OcclusionBoundaryJitter = 1e-4;
// 읽어 올 HZB mip 수 상한이다(2의 16승 — 렌더 크기 상한보다 크다).
constexpr uint32 MaxReadbackHzbMips = 16;

Mat4d OcclusionWallAt(double lift) noexcept {
    return Place(Vec3d(6.0, 4.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(600.0, 0.0, lift));
}

Mat4d OcclusionGridAt(uint32 index) noexcept {
    const double y = (static_cast<double>(index % OcclusionGridSide) - 1.5) * 100.0;
    const double z = (static_cast<double>(index / OcclusionGridSide) - 1.5) * 80.0;
    return Place(Vec3d(0.3, 0.3, 0.3), Rotator<double>(), Vec3d(900.0, y, z));
}

// 읽어 온 HZB furthest 피라미드다(mip마다 float).
class ReadbackHzb final : public render::OcclusionHzbSource {
public:
    explicit ReadbackHzb(Allocator& allocator) noexcept
        : values(allocator), bytesAllocator(&allocator) {
    }

    uint32 MipCount() const noexcept override {
        return mips;
    }

    IntVec2 MipSize(uint32 mip) const noexcept override {
        return IntVec2(static_cast<int32>(graphics::MipExtent(static_cast<uint32>(size.x), mip)),
                       static_cast<int32>(graphics::MipExtent(static_cast<uint32>(size.y), mip)));
    }

    float Depth(uint32 mip, int32 x, int32 y) const noexcept override {
        return values[offsets[mip] + static_cast<usize>(y) * MipSize(mip).x + x];
    }

    // handle의 텍스처를 mip마다 읽는다(R16Float는 fp16을 펼친다).
    bool Read(graphics::Device& device, render::RenderHandleTable& handles,
              render::RenderHandle handle, IntVec2 hzbSize, bool half) noexcept {
        size = hzbSize;
        mips = render::HzbMipCountFor(hzbSize);
        auto texture = handles.Texture(handle);
        if (!texture || mips > MaxReadbackHzbMips) {
            return false;
        }

        usize total = 0;
        for (uint32 mip = 0; mip < mips; ++mip) {
            offsets[mip] = total;
            total += static_cast<usize>(MipSize(mip).x) * MipSize(mip).y;
        }

        Array<uint8> bytes(*bytesAllocator);
        if (!values.TryResize(total)) {
            return false;
        }

        for (uint32 mip = 0; mip < mips; ++mip) {
            const usize texels = static_cast<usize>(MipSize(mip).x) * MipSize(mip).y;
            if (!bytes.TryResize(texels * (half ? sizeof(uint16) : sizeof(float)))) {
                return false;
            }

            if (!device.ReadTexture(texture.Value(), mip, 0, bytes.View())) {
                return false;
            }

            for (usize texel = 0; texel < texels; ++texel) {
                float value = 0.0f;
                if (half) {
                    uint16 bits = 0;
                    memcpy(&bits, bytes.Data() + texel * sizeof(uint16), sizeof(uint16));
                    value = Float16::FromBits(bits).ToFloat();
                } else {
                    memcpy(&value, bytes.Data() + texel * sizeof(float), sizeof(float));
                }

                values[offsets[mip] + texel] = value;
            }
        }

        return true;
    }

    Array<float> values;
    Allocator* bytesAllocator = nullptr;
    usize offsets[MaxReadbackHzbMips] = {};
    IntVec2 size;
    uint32 mips = 0;
};

// CPU 참조 판정(27.3절 — OcclusionCull.h): 경계 후보(bounds를 조금 늘리고 줄인 판정이 다름)는
// boundary를 세우고 결과를 쓰지 않는다.
bool ReferenceVisible(const Mat4d& localToWorld, const Vec3d& camera, const Vec3d& extent,
                      const Mat4d& translatedToClip, const Mat4d& viewToClip, bool ortho,
                      IntVec2 viewSize, const render::OcclusionHzbSource& hzb,
                      bool& boundary) noexcept {
    const Mat4d localToTranslated = localToWorld * Mat4d::Translation(-camera);
    bool results[2] = {};
    const double scales[2] = {1.0 + OcclusionBoundaryJitter, 1.0 - OcclusionBoundaryJitter};
    for (uint32 index = 0; index < 2; ++index) {
        const render::OcclusionBox box =
            render::OcclusionBoxCull(Vec3d(0.0, 0.0, 0.0), extent * scales[index],
                                     localToTranslated, translatedToClip, viewToClip, ortho);
        results[index] = render::IsVisibleOcclusion(box, viewSize, hzb);
    }

    boundary = results[0] != results[1];
    return results[0];
}

// 시퀀스 프레임 하나의 바뀜이다.
struct OcclusionStep {
    const char* label;
    // 벽 높이 올림(cm — 0이면 제자리), 벽 없음, 카메라 y 이동, cut, view 0 크기 줄임이다.
    double wallLift;
    bool wallRemoved;
    double cameraY;
    bool cut;
    bool shrinkView;
    // view 0에서 occlusion을 하는가와 기대(벽 뒤 cube 가림·2차 복구)다.
    bool expectOcclusion;
    bool expectCulled;
    bool expectRecovered;
};

// 렌더러 하나(occlusion 켬 또는 끔)다.
struct OcclusionRenderer {
    OcclusionRenderer(Allocator& allocator, WorkerScheduler& scheduler, bool occlusion) noexcept
        : renderer(allocator, MakeDesc(scheduler, occlusion)), gpu(allocator, renderer) {
    }

    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler, bool occlusion) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        desc.occlusion = occlusion;
        return desc;
    }

    render::Renderer renderer;
    render::RendererGpu gpu;
};

void RunOcclusionChecks(graphics::Device& device, Allocator& allocator,
                        render::RenderHandleTable& handles, render::GraphResourcePool& pool,
                        FrameArena& arena, render::PipelineCache& cache, WorkerScheduler& scheduler,
                        render::ShaderSet& set, SelfTestMaterial& material,
                        Span<const render::RenderMeshAdd> meshes,
                        Array<render::RenderHandle>& removals) noexcept {
    OcclusionRenderer on(allocator, scheduler, true);
    OcclusionRenderer off(allocator, scheduler, false);
    OcclusionRenderer* const runs[] = {&on, &off};
    for (OcclusionRenderer* run : runs) {
        run->renderer.SetMaterialContext(&material.context);
        Check(run->gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
              "the occlusion renderers open with the engine shader set");
    }

    const render::RenderMeshId cubeMesh = meshes[0].id;
    const render::RenderMeshId planeMesh = meshes[1].id;
    TestInstance instances[OcclusionInstanceCount];
    instances[OcclusionWall] = {Shape::Plane, OcclusionWallAt(0.0)};
    for (uint32 index = 0; index < OcclusionGridCount; ++index) {
        instances[1 + index] = {Shape::Cube, OcclusionGridAt(index)};
    }

    instances[1 + OcclusionGridCount] = {
        Shape::Cube, Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(), Vec3d(500.0, 420.0, 0.0))};
    instances[2 + OcclusionGridCount] = {
        Shape::Cube, Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(), Vec3d(500.0, -420.0, -60.0))};
    render::RenderInstanceAdd adds[OcclusionInstanceCount];
    for (uint32 index = 0; index < OcclusionInstanceCount; ++index) {
        adds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        adds[index].desc = InstanceDesc(index == OcclusionWall ? planeMesh : cubeMesh,
                                        instances[index].localToWorld);
    }

    // view 셋: 원근, view 사각형 offset이 있는 원근(HZB view 상대 규칙), 직교.
    render::ViewDesc views[OcclusionViewCount];
    for (uint32 index = 0; index < OcclusionViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
        views[index].horizontalFov = math::HalfPi<double>;
        views[index].nearPlane = 10.0;
        views[index].renderSize = IntVec2(256, 144);
        views[index].bufferSize = IntVec2(256, 144);
        // 정확 대조라 jitter가 없어야 한다(29.9절 — 기본 AA는 TAA).
        views[index].post.antiAliasing = render::AntiAliasingMethod::None;
    }

    views[1].bufferSize = IntVec2(300, 180);
    views[1].viewRectMin = IntVec2(20, 10);
    views[2].projection = render::ViewProjection::Orthographic;
    views[2].orthoWidth = 1600.0;
    views[2].orthoFarPlane = 4000.0;
    views[2].renderSize = IntVec2(128, 128);
    views[2].bufferSize = IntVec2(128, 128);

    const OcclusionStep steps[] = {
        {"first", 0.0, false, 0.0, false, false, false, false, false},
        {"static", 0.0, false, 0.0, false, false, true, true, false},
        {"strafe", 0.0, false, 40.0, false, false, true, true, false},
        {"wall raised", 600.0, false, 40.0, false, false, true, false, true},
        {"wall back", 0.0, false, 40.0, false, false, true, false, false},
        {"static again", 0.0, false, 40.0, false, false, true, true, false},
        {"wall removed", 0.0, true, 40.0, false, false, true, false, true},
        {"cut", 0.0, true, 40.0, true, false, false, false, false},
        {"resized", 0.0, true, 40.0, false, true, true, false, false}};
    const render::RenderSceneId scene{9, 1, 0};
    const render::RenderMaterialAdd materialAdd = material.Add();
    render::RenderView previousViews[OcclusionViewCount];
    bool wallPresent = true;
    uint64 frame = 1;
    for (const OcclusionStep& step : steps) {
        // 장면 바뀜(두 렌더러에 같은 packet).
        render::RenderInstanceTransform wallMove{
            adds[OcclusionWall].id, OcclusionWallAt(step.wallLift),
            OcclusionWallAt(step.wallLift).GetTranslation(), false};
        const render::RenderInstanceId wallRemove = adds[OcclusionWall].id;
        render::RendererFramePacket packet;
        packet.scene = scene;
        if (frame == 1) {
            packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
            packet.changes.meshAdds = meshes;
            packet.changes.adds = adds;
        } else if (step.wallRemoved && wallPresent) {
            packet.changes.removes = Span<const render::RenderInstanceId>(&wallRemove, 1);
            wallPresent = false;
        } else if (wallPresent &&
                   !(instances[OcclusionWall].localToWorld == wallMove.localToWorld)) {
            packet.changes.transforms = Span<const render::RenderInstanceTransform>(&wallMove, 1);
        }

        instances[OcclusionWall].localToWorld = wallMove.localToWorld;
        instances[OcclusionWall].drawn = wallPresent;
        for (render::ViewDesc& view : views) {
            view.cameraLocation = Vec3d(CameraX, step.cameraY, 0.0);
            view.cut = step.cut;
        }

        views[0].renderSize = step.shrinkView ? IntVec2(200, 112) : IntVec2(256, 144);
        views[0].bufferSize = views[0].renderSize;
        packet.views = Span<const render::ViewDesc>(views, OcclusionViewCount);
        render::RenderHandle depthHandles[2][OcclusionViewCount] = {};
        render::RenderHandle flagHandles[OcclusionViewCount] = {};
        render::RenderHandle currentHzb[OcclusionViewCount] = {};
        bool occluded[OcclusionViewCount] = {};
        Array<render::RenderHandle> retired(allocator);
        bool ok = true;
        for (uint32 runIndex = 0; ok && runIndex < 2; ++runIndex) {
            OcclusionRenderer& run = *runs[runIndex];
            render::RenderGraphDesc graphDesc;
            graphDesc.device = &device;
            graphDesc.handles = &handles;
            graphDesc.pool = &pool;
            graphDesc.arena = &arena;
            graphDesc.frame = frame;
            {
                render::RenderGraph graph(graphDesc);
                Array<render::RendererSceneOutput> outputs(allocator);
                ok = run.renderer.ApplyFrame(packet, frame).IsOk() &&
                     run.gpu.UploadScene(device, handles, scene).IsOk() &&
                     run.gpu.AddScenePasses(device, handles, graph, cache, scene, outputs, retired)
                         .IsOk() &&
                     outputs.Size() == OcclusionViewCount;
                Check(ok, "the occlusion scene applies, uploads and adds its scene passes");
                for (uint32 index = 0; ok && index < OcclusionViewCount; ++index) {
                    auto depth = graph.ExportTexture(outputs[index].depth);
                    ok = depth.IsOk();
                    depthHandles[runIndex][index] = ok ? depth.Value() : render::RenderHandle{};
                    if (ok && runIndex == 0) {
                        occluded[index] = outputs[index].occlusion;
                        auto flags = graph.ExportBuffer(outputs[index].cullingFlags,
                                                        graphics::ResourceAccess::SrvCompute);
                        ok = flags.IsOk();
                        flagHandles[index] = ok ? flags.Value() : render::RenderHandle{};
                        if (ok && !outputs[index].occlusionHzb.IsNull()) {
                            auto hzb = graph.ExportTexture(outputs[index].occlusionHzb);
                            ok = hzb.IsOk();
                            currentHzb[index] = ok ? hzb.Value() : render::RenderHandle{};
                        }
                    }
                }

                auto executed =
                    ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
                Check(executed.IsOk(), "the occlusion graph executes");
                if (!executed && ok) {
                    printf("    graph error: %.*s\n",
                           static_cast<int>(graph.LastError().ByteCount()),
                           graph.LastError().Data());
                }

                ok = ok && executed.IsOk();
            }

            // 그래프가 끝난 뒤(소멸자가 arena를 쓴다) arena를 비운다.
            Check(device.WaitIdle().IsOk(), "the device finishes the occlusion frame");
            (void)arena.Reset();
        }

        for (uint32 index = 0; ok && index < OcclusionViewCount; ++index) {
            const render::RenderViewResult& result = on.renderer.Views()[index];
            const render::RenderView& view = result.view;
            const bool expectOcclusion = step.expectOcclusion && !(index == 0 && step.shrinkView);
            Check(occluded[index] == expectOcclusion,
                  "occlusion runs exactly when the view continues with a same-size HZB");
            // (가) 누락 0: occlusion 끈 렌더러와 깊이가 bit로 같다.
            const usize pixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
            Array<float> depthOn(allocator);
            Array<float> depthOff(allocator);
            auto textureOn = handles.Texture(depthHandles[0][index]);
            auto textureOff = handles.Texture(depthHandles[1][index]);
            const bool depthRead =
                textureOn && textureOff && depthOn.TryResize(pixels) &&
                depthOff.TryResize(pixels) &&
                device
                    .ReadTexture(textureOn.Value(), 0, 0,
                                 Span<uint8>(reinterpret_cast<uint8*>(depthOn.Data()),
                                             pixels * sizeof(float)))
                    .IsOk() &&
                device
                    .ReadTexture(textureOff.Value(), 0, 0,
                                 Span<uint8>(reinterpret_cast<uint8*>(depthOff.Data()),
                                             pixels * sizeof(float)))
                    .IsOk();
            Check(depthRead && memcmp(depthOn.Data(), depthOff.Data(), pixels * sizeof(float)) == 0,
                  "the occlusion-culled depth is bit identical to the unculled depth");
            // 표지(후보 = 가시 행 순)다.
            const usize candidates = result.visibleRows.Size();
            Array<uint32> flags(allocator);
            auto flagBuffer = handles.Buffer(flagHandles[index]);
            const bool flagRead =
                flagBuffer && flags.TryResize(candidates > 0 ? candidates : 1) &&
                device
                    .ReadBuffer(flagBuffer.Value(), 0,
                                Span<uint8>(reinterpret_cast<uint8*>(flags.Data()),
                                            flags.Size() * sizeof(uint32)))
                    .IsOk();
            Check(flagRead, "the culling flags read back");
            if (!flagRead) {
                continue;
            }

            // (나) V_ref ⊆ V_submit: CPU ray로 3 픽셀 이상 보이는 인스턴스는 표지가 0이 아니다.
            Array<double> viewZ(allocator);
            Array<uint32> hitIds(allocator);
            uint32 visiblePixels[OcclusionInstanceCount] = {};
            if (viewZ.TryResize(pixels) && hitIds.TryResize(pixels)) {
                ReferenceDepth(view, Span<const TestInstance>(instances, OcclusionInstanceCount),
                               viewZ, hitIds);
                for (const uint32 id : hitIds) {
                    if (id != NoHit) {
                        ++visiblePixels[id / FacesPerInstance];
                    }
                }
            }

            uint32 missing = 0;
            uint32 culledGrid = 0;
            uint32 recovered = 0;
            for (usize candidate = 0; candidate < candidates; ++candidate) {
                const uint32 row = result.visibleRows[candidate];
                const uint32 flag = flags[candidate];
                recovered += flag == 2u ? 1u : 0u;
                culledGrid += flag == 0u && row >= 1 && row <= OcclusionGridCount ? 1u : 0u;
                if (row < OcclusionInstanceCount &&
                    visiblePixels[row] >= OcclusionMinVisiblePixels && flag == 0u) {
                    ++missing;
                }
            }

            if (missing != 0) {
                printf("    %s view %u: %u visible instances were not submitted\n", step.label,
                       index, missing);
            }

            Check(missing == 0, "every instance the CPU reference sees is submitted");
            if (!expectOcclusion) {
                bool allFirst = true;
                for (usize candidate = 0; candidate < candidates; ++candidate) {
                    allFirst = allFirst && flags[candidate] == 1u;
                }

                Check(allFirst, "without occlusion every candidate is visible in the first phase");
            } else if (index == 0) {
                if (step.expectCulled) {
                    Check(culledGrid >= OcclusionGridCount / 2,
                          "the cubes behind the wall are culled");
                }

                if (step.expectRecovered) {
                    Check(recovered > 0, "the second phase recovers cubes the old HZB hid");
                }
            }

            // GPU 판정 = CPU 참조(읽어 온 직전·현재 HZB, 경계 후보 제외).
            if (!expectOcclusion) {
                continue;
            }

            // HZB 형식은 첫 장면 pass에서 정해진다(장치 storage 능력 — 22.9.1절).
            const bool half = on.gpu.HzbPixelFormat() == graphics::PixelFormat::R16Float;
            const render::RendererHzbHandles previousHzb = on.gpu.PreviousHzb(scene, view.id);
            ReadbackHzb previous(allocator);
            ReadbackHzb current(allocator);
            const bool hzbRead =
                !previousHzb.IsNull() &&
                previous.Read(device, handles, previousHzb.furthest, previousHzb.size, half) &&
                current.Read(device, handles, currentHzb[index],
                             render::HzbSizeFor(view.renderSize), half);
            Check(hzbRead, "the previous and current HZB read back");
            if (!hzbRead) {
                continue;
            }

            const render::RenderScene* sceneRows = on.renderer.FindScene(scene);
            const render::RenderView& previousView = previousViews[index];
            const bool ortho = view.projection == render::ViewProjection::Orthographic;
            uint32 compared = 0;
            uint32 skipped = 0;
            uint32 differs = 0;
            for (usize candidate = 0; sceneRows != nullptr && candidate < candidates; ++candidate) {
                const uint32 row = result.visibleRows[candidate];
                const Vec3d extent =
                    row == OcclusionWall ? Vec3d(50.0, 50.0, 0.0) : Vec3d(50.0, 50.0, 50.0);
                bool boundary = false;
                const bool first = ReferenceVisible(
                    sceneRows->PreviousLocalToWorld(row), previousView.cameraLocation, extent,
                    previousView.translatedWorldToClip, previousView.viewToClip, ortho,
                    previousView.renderSize, previous, boundary);
                uint32 expected = first ? 1u : 0u;
                if (!boundary && !first) {
                    const bool second =
                        ReferenceVisible(sceneRows->LocalToWorld(row), view.cameraLocation, extent,
                                         view.translatedWorldToClip, view.viewToClip, ortho,
                                         view.renderSize, current, boundary);
                    expected = second ? 2u : 0u;
                }

                if (boundary) {
                    ++skipped;
                    continue;
                }

                ++compared;
                differs += flags[candidate] == expected ? 0u : 1u;
            }

            if (differs != 0) {
                printf("    %s view %u: %u of %u flags differ from the CPU reference (%u on a "
                       "boundary)\n",
                       step.label, index, differs, compared, skipped);
            }

            Check(differs == 0 && compared > 0,
                  "the GPU occlusion flags match the CPU reference on the read-back HZBs");
        }

        for (uint32 index = 0; index < OcclusionViewCount; ++index) {
            previousViews[index] = on.renderer.Views()[index].view;
        }

        for (const render::RenderHandle handle :
             Span<const render::RenderHandle>(&depthHandles[0][0], 2 * OcclusionViewCount)) {
            if (!handle.IsNull()) {
                BeginRetireHandle(device, handles, handle, removals);
            }
        }

        for (uint32 index = 0; index < OcclusionViewCount; ++index) {
            for (const render::RenderHandle handle : {flagHandles[index], currentHzb[index]}) {
                if (!handle.IsNull()) {
                    BeginRetireHandle(device, handles, handle, removals);
                }
            }
        }

        // 직전 HZB handle은 이 프레임을 읽은 뒤 회수한다.
        for (const render::RenderHandle handle : retired) {
            BeginRetireHandle(device, handles, handle, removals);
        }

        ++frame;
    }

    for (OcclusionRenderer* run : runs) {
        Array<render::RenderHandle> closed(allocator);
        run->gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            BeginRetireHandle(device, handles, handle, removals);
        }
    }
}

namespace {

// 5부(VC2b — Renderer 36.5절): VoxelConeTracing voxel화. 단계 둘(voxel 10·20 cm, 페이지 4³)의
// clipmap으로 회전·비균일 cube, 세운 Plane, 페이지 경계를 걸친 작은 cube, 단계 1에만 드는 cube를
// voxel화해 brick atlas readback이 CPU 참조 voxel화(같은 13축 분리축 판정 — 경계 여유 안 판정은
// 제외)와 같은지, 페이지 표가 clipmap과 같은지 본다. 둘째 프레임(변화 없음)은 아무 페이지도 다시
// 만들지 않고, 셋째 프레임(작은 cube 이동)은 옛·새 경계와 겹친 점유 페이지만 다시 만든다.
constexpr uint32 VoxelCheckInstanceCount = 4;
constexpr uint32 VoxelMovedInstance = 2;
// CPU 참조 판정 여유(brick voxel 단위 — GPU float 행렬·위치 반올림보다 넉넉하다)다.
constexpr double VoxelCheckMargin = 1.0e-3;
// 채워진 voxel 하한(공허 방지 — 네 물체가 두 단계에 걸쳐 수천 voxel을 채운다)이다.
constexpr uint32 VoxelCheckMinFilled = 1000;
// voxel화가 쓰는 opacity 값(RGBA8 r)이다.
constexpr uint8 VoxelOpaqueByte = 0xFF;
constexpr uint32 VoxelTexelBytes = 4;
constexpr uint32 VoxelPrintedMismatches = 4;

render::VoxelConeTracingSettings VoxelCheckSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    settings.brickPoolResolution = 128;
    // 한 프레임에 모든 점유 페이지를 만든다(예산 순서는 단위 시험이 본다).
    settings.brickUpdatesPerFrame = 64;
    return settings;
}

struct VoxelCheckInstance {
    Shape shape = Shape::Cube;
    Mat4d localToWorld;
};

// 인스턴스 삼각형을 그 페이지 brick voxel 좌표로 옮겨 붙인다(렌더러와 같은 행렬 — double).
bool AppendVoxelTriangles(const render::VoxelConeTracingSettings& settings, uint32 level,
                          const IntVec3& page, const VoxelCheckInstance& instance,
                          Array<Vec3d>& out) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(
        instance.shape == Shape::Cube ? render::BuiltinMesh::Cube : render::BuiltinMesh::Plane);
    const render::VoxelLocalToVoxel rows =
        render::ComputeVoxelLocalToVoxel(settings, level, page, instance.localToWorld);
    for (const uint16 index : data.indices) {
        const float* position = data.vertices[index].position;
        const Vec4d local(position[0], position[1], position[2], 1.0);
        if (!out.TryPushBack(Vec3d(Dot(rows.rows[0], local), Dot(rows.rows[1], local),
                                   Dot(rows.rows[2], local)))) {
            return false;
        }
    }

    return true;
}

// atlas·페이지 표 readback을 clipmap·CPU 참조와 대조한다. 채워진 voxel 수를 filled에 더한다.
void CompareVoxelBricks(const char* step, graphics::Device& device,
                        render::RenderHandleTable& handles, Allocator& allocator,
                        const render::RendererGpu::VoxelConeTracingInfo& info,
                        const render::VoxelConeTracingSettings& settings,
                        Span<const VoxelCheckInstance> instances, uint32& filled) noexcept {
    Check(info.clipmap != nullptr && !info.atlas.IsNull() && !info.pageTable.IsNull(),
          "the voxel cone tracing view has its brick atlas, page table and clipmap");
    if (info.clipmap == nullptr || info.atlas.IsNull() || info.pageTable.IsNull()) {
        return;
    }

    const render::VoxelClipmap& clipmap = *info.clipmap;
    const uint32 resolution = settings.brickPoolResolution;
    Array<uint8> atlas(allocator);
    Array<uint32> table(allocator);
    Array<uint32> expectedTable(allocator);
    auto atlasTexture = handles.Texture(info.atlas);
    auto tableTexture = handles.Texture(info.pageTable);
    const usize atlasBytes =
        static_cast<usize>(resolution) * resolution * resolution * VoxelTexelBytes;
    const bool read = atlasTexture && tableTexture && atlas.TryResize(atlasBytes) &&
                      table.TryResize(clipmap.PageTableTexelCount()) &&
                      expectedTable.TryResize(clipmap.PageTableTexelCount()) &&
                      device.ReadTexture(atlasTexture.Value(), 0, 0, atlas.View()).IsOk() &&
                      device
                          .ReadTexture(tableTexture.Value(), 0, 0,
                                       Span<uint8>(reinterpret_cast<uint8*>(table.Data()),
                                                   table.Size() * sizeof(uint32)))
                          .IsOk() &&
                      clipmap.FillPageTable(expectedTable.View());
    Check(read, "the voxel brick atlas and page table read back");
    if (!read) {
        return;
    }

    Check(memcmp(table.Data(), expectedTable.Data(), table.Size() * sizeof(uint32)) == 0,
          "the voxel page table matches the clipmap bricks");
    Array<Vec3d> triangles(allocator);
    Array<uint8> opacity(allocator);
    Array<uint8> ambiguous(allocator);
    constexpr uint32 brickVoxels =
        render::VoxelBrickSize * render::VoxelBrickSize * render::VoxelBrickSize;
    if (!opacity.TryResize(brickVoxels) || !ambiguous.TryResize(brickVoxels)) {
        Check(false, "voxel reference storage allocates");
        return;
    }

    uint32 mismatches = 0;
    uint32 skipped = 0;
    uint32 bricks = 0;
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    for (uint32 level = 0; level < settings.levels; ++level) {
        const IntVec3 origin = clipmap.WindowOrigin(level);
        for (int32 z = 0; z < pages; ++z) {
            for (int32 y = 0; y < pages; ++y) {
                for (int32 x = 0; x < pages; ++x) {
                    const IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    const uint32 brick = clipmap.BrickOf(level, page);
                    if (brick == render::VoxelNoBrick || !clipmap.IsOccupied(level, page)) {
                        continue;
                    }

                    ++bricks;
                    triangles.Clear();
                    bool built = true;
                    for (const VoxelCheckInstance& instance : instances) {
                        built = built &&
                                AppendVoxelTriangles(settings, level, page, instance, triangles);
                    }

                    built = built &&
                            render::ComputeVoxelizeReference(triangles.View(), VoxelCheckMargin,
                                                             opacity.View(), ambiguous.View());
                    if (!built) {
                        Check(false, "the voxel CPU reference is built");
                        return;
                    }

                    const IntVec3 texel = render::VoxelBrickOrigin(settings, brick);
                    for (uint32 voxel = 0; voxel < brickVoxels; ++voxel) {
                        const uint32 vx = voxel % render::VoxelBrickSize;
                        const uint32 vy = (voxel / render::VoxelBrickSize) % render::VoxelBrickSize;
                        const uint32 vz = voxel / (render::VoxelBrickSize * render::VoxelBrickSize);
                        const usize offset =
                            ((static_cast<usize>(texel.z + vz) * resolution + (texel.y + vy)) *
                                 resolution +
                             (texel.x + vx)) *
                            VoxelTexelBytes;
                        const uint8* gpu = atlas.Data() + offset;
                        const bool gpuOpaque = gpu[0] == VoxelOpaqueByte;
                        const bool clean =
                            (gpu[0] == 0 || gpuOpaque) && gpu[1] == 0 && gpu[2] == 0 && gpu[3] == 0;
                        filled += gpuOpaque ? 1u : 0u;
                        if (ambiguous[voxel] != 0 && clean) {
                            ++skipped;
                            continue;
                        }

                        if (!clean || gpuOpaque != (opacity[voxel] != 0)) {
                            if (mismatches < VoxelPrintedMismatches) {
                                printf("    %s voxel %s level %u page (%d, %d, %d) voxel (%u, %u, "
                                       "%u): gpu (%u, %u, %u, %u) expected opacity %u\n",
                                       backendName, step, static_cast<unsigned>(level), page.x,
                                       page.y, page.z, static_cast<unsigned>(vx),
                                       static_cast<unsigned>(vy), static_cast<unsigned>(vz),
                                       static_cast<unsigned>(gpu[0]), static_cast<unsigned>(gpu[1]),
                                       static_cast<unsigned>(gpu[2]), static_cast<unsigned>(gpu[3]),
                                       static_cast<unsigned>(opacity[voxel]));
                            }

                            ++mismatches;
                        }
                    }
                }
            }
        }
    }

    printf("    %s voxel %s: bricks %u, mismatches %u, ambiguous skipped %u\n", backendName, step,
           static_cast<unsigned>(bricks), static_cast<unsigned>(mismatches),
           static_cast<unsigned>(skipped));
    Check(bricks > 0 && mismatches == 0,
          "voxel brick opacity matches the CPU reference voxelization");
}

// 상자와 겹친 창 안 점유 페이지(단계, 페이지)를 모은다(clipmap MarkDirty와 같은 floor 범위).
void CollectVoxelPages(const render::VoxelClipmap& clipmap,
                       const render::VoxelConeTracingSettings& settings, const Vec3d& min,
                       const Vec3d& max, Array<render::VoxelPageUpdate>& out) noexcept {
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    for (uint32 level = 0; level < settings.levels; ++level) {
        const double size = render::VoxelPageSizeOfLevel(settings, level);
        const IntVec3 origin = clipmap.WindowOrigin(level);
        const IntVec3 lo(static_cast<int32>(floor(min.x / size)),
                         static_cast<int32>(floor(min.y / size)),
                         static_cast<int32>(floor(min.z / size)));
        const IntVec3 hi(static_cast<int32>(floor(max.x / size)),
                         static_cast<int32>(floor(max.y / size)),
                         static_cast<int32>(floor(max.z / size)));
        for (int32 z = math::Max(lo.z, origin.z); z <= math::Min(hi.z, origin.z + pages - 1); ++z) {
            for (int32 y = math::Max(lo.y, origin.y); y <= math::Min(hi.y, origin.y + pages - 1);
                 ++y) {
                for (int32 x = math::Max(lo.x, origin.x);
                     x <= math::Min(hi.x, origin.x + pages - 1); ++x) {
                    const IntVec3 page(x, y, z);
                    if (!clipmap.IsOccupied(level, page)) {
                        continue;
                    }

                    bool present = false;
                    for (const render::VoxelPageUpdate& entry : out) {
                        present = present || (entry.level == level && entry.page == page);
                    }

                    if (!present) {
                        (void)out.TryPushBack(render::VoxelPageUpdate{level, page, 0});
                    }
                }
            }
        }
    }
}

void RunVoxelConeTracingChecks(graphics::Device& device, Allocator& allocator,
                               render::RenderHandleTable& handles, render::GraphResourcePool& pool,
                               FrameArena& arena, render::PipelineCache& cache,
                               WorkerScheduler& scheduler, render::ShaderSet& set,
                               SelfTestMaterial& material, Span<const render::RenderMeshAdd> meshes,
                               Array<render::RenderHandle>& removals) noexcept {
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    render::Renderer renderer(allocator, desc);
    renderer.SetMaterialContext(&material.context);
    render::RendererGpuDesc gpuDesc;
    const render::VoxelConeTracingSettings settings = VoxelCheckSettings();
    gpuDesc.voxelConeTracing = settings;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    Check(gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
          "the voxel cone tracing renderer opens with the engine shader set");
    // 결정 GI가 VoxelConeTracing이 되려면 장치 능력을 넣는다(36.4a절 — lane 없는 시험).
    renderer.SetIndirectLightingCaps(gpu.IndirectLightingCapsFor(device));
    renderer.SetWireframeFill(device.Caps().features.wireframeFill);

    // 카메라 (CameraX, 0, 0): 단계 0 창은 x [CameraX − 384.5, CameraX + 255.5), y·z [−320, 320),
    // 단계 1 창은 x [CameraX − 704.5, CameraX + 575.5), y·z [−640, 640)이다.
    VoxelCheckInstance instances[VoxelCheckInstanceCount] = {
        {Shape::Cube,
         Place(Vec3d(1.0, 0.5, 1.5), Rotator<double>(20.0, 30.0, 0.0), Vec3d(150.0, 40.0, 20.0))},
        {Shape::Plane,
         Place(Vec3d(2.0, 2.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(100.0, -150.0, -50.0))},
        // 페이지 경계 x = CameraX − 224.5를 걸친다.
        {Shape::Cube, Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(0.0, 15.0, 0.0),
                            Vec3d(-200.0, 100.0, -100.0))},
        // 단계 0 창 밖, 단계 1 창 안이다.
        {Shape::Cube,
         Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 0.0, 30.0), Vec3d(450.0, 0.0, 0.0))}};
    render::RenderInstanceAdd adds[VoxelCheckInstanceCount];
    for (uint32 index = 0; index < VoxelCheckInstanceCount; ++index) {
        adds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        adds[index].desc =
            InstanceDesc(instances[index].shape == Shape::Cube ? meshes[0].id : meshes[1].id,
                         instances[index].localToWorld);
    }

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    const render::RenderSceneId scene{11, 1, 0};
    const render::RenderMaterialAdd materialAdd = material.Add();
    const Mat4d moved =
        Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(0.0, 15.0, 0.0), Vec3d(-200.0, 100.0, -40.0));
    Vec3d movedOldMin;
    Vec3d movedOldMax;
    uint32 filled = 0;
    for (uint64 frame = 1; frame <= 3; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = scene;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        render::RenderInstanceTransform move{adds[VoxelMovedInstance].id, moved,
                                             moved.GetTranslation(), false};
        if (frame == 1) {
            packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
            packet.changes.meshAdds = meshes;
            packet.changes.adds = adds;
        } else if (frame == 3) {
            const render::RenderScene* before = renderer.FindScene(scene);
            if (before != nullptr) {
                const BoxSphereBounds<double>& bounds = before->WorldBounds(VoxelMovedInstance);
                movedOldMin = bounds.origin - bounds.boxExtent;
                movedOldMax = bounds.origin + bounds.boxExtent;
            }

            packet.changes.transforms = Span<const render::RenderInstanceTransform>(&move, 1);
            instances[VoxelMovedInstance].localToWorld = moved;
        }

        Array<render::RenderHandle> retired(allocator);
        bool ok = false;
        {
            render::RenderGraphDesc graphDesc;
            graphDesc.device = &device;
            graphDesc.handles = &handles;
            graphDesc.pool = &pool;
            graphDesc.arena = &arena;
            graphDesc.frame = frame;
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, scene).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, scene, outputs, retired).IsOk();
            Check(ok, "the voxel scene applies, uploads and adds its scene passes");
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the voxel graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = ok && executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the voxel frame");
        (void)arena.Reset();
        const render::RendererGpu::VoxelConeTracingInfo info =
            gpu.LatestVoxelConeTracing(scene, view.id);
        if (ok && info.clipmap != nullptr) {
            const char* step = frame == 1 ? "first" : frame == 2 ? "static" : "moved";
            if (frame == 1) {
                // 첫 프레임은 모든 점유 페이지를 만든다.
                uint32 occupied = 0;
                Array<uint32> table(allocator);
                if (table.TryResize(info.clipmap->PageTableTexelCount()) &&
                    info.clipmap->FillPageTable(table.View())) {
                    for (const uint32 texel : table) {
                        occupied += texel != render::VoxelNoBrick ? 1u : 0u;
                    }
                }

                printf("    %s voxel first: updates %u, sections %llu\n", backendName,
                       static_cast<unsigned>(info.updates.Size()),
                       static_cast<unsigned long long>(info.sectionCount));
                Check(info.updates.Size() == occupied && occupied > 0 &&
                          info.sectionCount >= occupied,
                      "the first voxel frame builds every occupied page");
            } else if (frame == 2) {
                Check(info.updates.IsEmpty() && info.sectionCount == 0,
                      "an unchanged voxel frame rebuilds no page");
            } else {
                // 옮긴 cube의 옛·새 경계와 겹친 점유 페이지만 다시 만든다.
                Array<render::VoxelPageUpdate> expected(allocator);
                const render::RenderScene* after = renderer.FindScene(scene);
                if (after != nullptr) {
                    const BoxSphereBounds<double>& bounds = after->WorldBounds(VoxelMovedInstance);
                    CollectVoxelPages(*info.clipmap, settings, movedOldMin, movedOldMax, expected);
                    CollectVoxelPages(*info.clipmap, settings, bounds.origin - bounds.boxExtent,
                                      bounds.origin + bounds.boxExtent, expected);
                }

                bool same = !expected.IsEmpty() && expected.Size() == info.updates.Size();
                for (const render::VoxelPageUpdate& update : info.updates) {
                    bool found = false;
                    for (const render::VoxelPageUpdate& entry : expected) {
                        found = found || (entry.level == update.level && entry.page == update.page);
                    }

                    same = same && found;
                }

                printf("    %s voxel moved: updates %u, expected %u\n", backendName,
                       static_cast<unsigned>(info.updates.Size()),
                       static_cast<unsigned>(expected.Size()));
                Check(same, "a moved instance rebuilds exactly the occupied pages its old and new "
                            "bounds touch");
            }

            uint32 stepFilled = 0;
            CompareVoxelBricks(step, device, handles, allocator, info, settings, instances,
                               stepFilled);
            filled = math::Max(filled, stepFilled);
        }

        for (const render::RenderHandle handle : retired) {
            BeginRetireHandle(device, handles, handle, removals);
        }
    }

    Check(filled >= VoxelCheckMinFilled, "the voxel scene fills enough voxels");
    Array<render::RenderHandle> closed(allocator);
    gpu.Close(device, closed);
    for (const render::RenderHandle handle : closed) {
        BeginRetireHandle(device, handles, handle, removals);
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
        SelfTestMaterial selfTestMaterial(allocator);
        Check(selfTestMaterial.ready, "the self-test material is built");
        renderer.SetMaterialContext(&selfTestMaterial.context);
        const render::RenderMaterialAdd materialAdd = selfTestMaterial.Add();
        render::RendererGpu gpu(allocator, renderer);
        Check(gpu.Open(*set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
              "the scene pass shaders and maps are found in the engine shader set");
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
             false},
            // 화면을 덮는 배경 Plane(3부 HZB: view 가장자리 깊이가 0이 아니어야 clamp·사각형 밖
            // 읽기가 잡힌다).
            {Shape::Plane, Place(Vec3d(60.0, 60.0, 1.0), Rotator<double>(90.0, 0.0, 0.0),
                                 Vec3d(1500.0, 0.0, 0.0))}};
        const TestInstance sceneB[] = {
            {Shape::Cube, Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(0.0, 45.0, 0.0),
                                Vec3d(500.0, 100.0, 0.0))}};
        constexpr uint32 SceneACount = 6;
        render::RenderInstanceAdd addsA[SceneACount];
        for (uint32 index = 0; index < SceneACount; ++index) {
            const uint32 mesh = index == 4 ? 2 : (sceneA[index].shape == Shape::Cube ? 0 : 1);
            addsA[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
            addsA[index].desc = InstanceDesc(meshAdds[mesh].id, sceneA[index].localToWorld);
        }

        const render::RenderInstanceAdd addsB[] = {
            {render::RenderInstanceId{SlotHandle{0, 1}},
             InstanceDesc(meshAdds[0].id, sceneB[0].localToWorld)}};

        // view: 원근 64², 직교 64², 원근 view 사각형(버퍼 80×72 안의 (8, 5)부터 61×50 — 홀수·
        // 비정사각이라 HZB 가장자리 clamp를 탄다).
        render::ViewDesc views[3];
        for (uint32 index = 0; index < 3; ++index) {
            views[index].id = render::ViewId{SlotHandle{index, 1}};
            views[index].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
            views[index].renderSize = IntVec2(64, 64);
            views[index].bufferSize = IntVec2(64, 64);
            // 정확 대조라 jitter가 없어야 한다(29.9절 — 기본 AA는 TAA).
            views[index].post.antiAliasing = render::AntiAliasingMethod::None;
        }

        views[1].projection = render::ViewProjection::Orthographic;
        views[1].orthoWidth = 1600.0;
        views[1].orthoFarPlane = 5000.0;
        views[2].renderSize = IntVec2(61, 50);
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
                packetA.changes.materialAdds =
                    Span<const render::RenderMaterialAdd>(&materialAdd, 1);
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
            // 직전 HZB 확인용: 이번 프레임 전에 담긴 장면 A의 HZB다.
            render::RendererHzbHandles beforeA[3];
            for (uint32 index = 0; index < 3; ++index) {
                beforeA[index] = gpu.LatestHzb(idA, views[index].id);
            }

            Array<render::RenderHandle> frameRetired(allocator);
            // 같은 lane 프레임에 장면 둘: A를 적용·기록한 뒤 B를 적용·기록하고 한 그래프로
            // 실행한다.
            bool ok = true;
            Array<render::RenderView> recordedA(allocator);
            Array<render::RenderView> recordedB(allocator);
            {
                render::RenderGraph graph(graphDesc);
                Array<render::RendererSceneOutput> outputs(allocator);
                ok = renderer.ApplyFrame(packetA, frame).IsOk() &&
                     gpu.UploadScene(device, handles, idA).IsOk() &&
                     gpu.AddScenePasses(device, handles, graph, cache, idA, outputs, frameRetired)
                         .IsOk() &&
                     outputs.Size() == 3;
                Check(ok, "scene A applies, uploads and adds the depth prepass for three views");
                // 직전 HZB: 처음 프레임은 없고, 2프레임째는 1프레임 export이며 그 handle은
                // retired로 온다.
                for (uint32 index = 0; ok && index < 3; ++index) {
                    const render::RendererHzbHandles previous =
                        gpu.PreviousHzb(idA, views[index].id);
                    if (frame == 1) {
                        Check(previous.IsNull() && beforeA[index].IsNull(),
                              "the first frame has no previous HZB");
                    } else {
                        Check(!previous.IsNull() && previous.furthest == beforeA[index].furthest &&
                                  previous.closest == beforeA[index].closest,
                              "the previous HZB is the last frame's export");
                        Check(frameRetired.Contains(beforeA[index].furthest) &&
                                  frameRetired.Contains(beforeA[index].closest),
                              "the last frame's HZB handles are handed back for retire");
                    }
                }

                for (const render::RenderViewResult& view : renderer.Views()) {
                    (void)recordedA.TryPushBack(view.view);
                }

                // 한 묶음 이상이 instanceListOffset ≠ 0이다(cube Back, cube Front, Plane Back).
                Check(!renderer.Views().IsEmpty() && renderer.Views()[0].batches.Size() >= 3,
                      "the perspective view has at least three draw batches");
                ok = ok && renderer.ApplyFrame(packetB, frame).IsOk() &&
                     gpu.UploadScene(device, handles, idB).IsOk() &&
                     gpu.AddScenePasses(device, handles, graph, cache, idB, outputs, frameRetired)
                         .IsOk() &&
                     outputs.Size() == 4;
                Check(ok, "scene B applies and draws into the same graph");
                // 처음 프레임은 velocity가 없고 이어지는 프레임은 view마다 있다. HZB는 매번 있다.
                for (const render::RendererSceneOutput& output : outputs) {
                    Check(output.velocity.IsNull() == (frame == 1),
                          "velocity outputs follow the view history");
                    Check(!output.hzbFurthest.IsNull() && !output.hzbClosest.IsNull(),
                          "every view outputs both HZB pyramids");
                }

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
                CheckSceneHzb(device, allocator, handles, gpu, idA, recordedA.View(),
                              Span<const render::RenderHandle>(exportedA, 3), label);
                CheckSceneHzb(device, allocator, handles, gpu, idB, recordedB.View(),
                              Span<const render::RenderHandle>(exportedB, 1), label);
            }

            // 직전 HZB handle은 그래프를 실행한 뒤 회수한다.
            for (const render::RenderHandle handle : frameRetired) {
                BeginRetireHandle(device, handles, handle, removals);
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

        // 3부 직전 HZB 제외(3프레임째, 장면 A만): view 0은 HZB 크기가 바뀌고, view 1은 cut이고,
        // view 2는 빠진다 — 셋 다 PreviousHzb가 비고 직전 handle 세 쌍이 모두 retired로 온다.
        {
            render::RendererHzbHandles lastFrame[3];
            for (uint32 index = 0; index < 3; ++index) {
                lastFrame[index] = gpu.LatestHzb(idA, views[index].id);
            }

            render::ViewDesc frame3Views[2] = {views[0], views[1]};
            frame3Views[0].renderSize = IntVec2(20, 20);
            frame3Views[1].cut = true;
            render::RendererFramePacket packet;
            packet.scene = idA;
            packet.views = frame3Views;
            render::RenderGraphDesc graphDesc;
            graphDesc.device = &device;
            graphDesc.handles = &handles;
            graphDesc.pool = &pool;
            graphDesc.arena = &arena;
            graphDesc.frame = 3;
            Array<render::RenderHandle> frameRetired(allocator);
            {
                render::RenderGraph graph(graphDesc);
                Array<render::RendererSceneOutput> outputs(allocator);
                const bool added =
                    renderer.ApplyFrame(packet, 3).IsOk() &&
                    gpu.UploadScene(device, handles, idA).IsOk() &&
                    gpu.AddScenePasses(device, handles, graph, cache, idA, outputs, frameRetired)
                        .IsOk() &&
                    outputs.Size() == 2;
                Check(added, "scene A records the third frame with two views");
                Check(gpu.PreviousHzb(idA, views[0].id).IsNull(),
                      "a view whose HZB size changed has no previous HZB");
                Check(gpu.PreviousHzb(idA, views[1].id).IsNull(), "a cut view has no previous HZB");
                Check(gpu.PreviousHzb(idA, views[2].id).IsNull() &&
                          gpu.LatestHzb(idA, views[2].id).IsNull(),
                      "a view missing from the frame has no HZB");
                bool handedBack = true;
                for (const render::RendererHzbHandles& previous : lastFrame) {
                    handedBack = handedBack && !previous.IsNull() &&
                                 frameRetired.Contains(previous.furthest) &&
                                 frameRetired.Contains(previous.closest);
                }

                Check(handedBack,
                      "every last-frame HZB handle, the missing view's too, is retired");
                auto executed =
                    added ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
                Check(executed.IsOk(), "the third frame graph executes");
            }

            Check(device.WaitIdle().IsOk(), "the device finishes the third frame");
            for (const render::RenderHandle handle : frameRetired) {
                BeginRetireHandle(device, handles, handle, removals);
            }

            (void)arena.Reset();
        }

        VelocityBench bench{&device, &allocator, &handles, &pool,    &arena,
                            &cache,  &renderer,  &gpu,     &removals};
        RunVelocityChecks(bench, meshAdds[0].id, meshAdds[1].id, views[0], views[1]);
        // 4부(RS4c): occlusion 시퀀스(따로 만든 렌더러 둘 — occlusion 켬·끔).
        RunOcclusionChecks(device, allocator, handles, pool, arena, cache, scheduler, *set,
                           selfTestMaterial, Span<const render::RenderMeshAdd>(meshAdds, 2),
                           removals);
        // 5부(VC2b): VoxelConeTracing voxel화(따로 만든 렌더러 — voxel 설정).
        RunVoxelConeTracingChecks(device, allocator, handles, pool, arena, cache, scheduler, *set,
                                  selfTestMaterial, Span<const render::RenderMeshAdd>(meshAdds, 2),
                                  removals);

        // 정리: GPU Scene 버퍼, subsurface profile atlas, 광원 profile atlas(32.14.6절 RS9e3b),
        // 마지막 HZB handle은 RendererGpu가 돌려주고 여기서 회수한다(장면 셋의 버퍼 셋 + 장면마다
        // subsurface atlas 하나 + 장면마다 광원 profile atlas 하나 + view마다 피라미드 둘 — A 둘
        // (3프레임째), B 하나, C 둘).
        Array<render::RenderHandle> retired(allocator);
        gpu.Close(device, retired);
        Check(retired.Size() == 3 + 3 + 3 + 2 * (2 + 1 + 2),
              "every scene GPU Scene buffer, subsurface atlas, light profile atlas and HZB handle "
              "is handed back");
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
