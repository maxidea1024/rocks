#include "MaterialSceneSurfaceTrace.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderBufferUpload.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstancePayload.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderSkinBone.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>

#include <stddef.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

// 물체의 칸 한 변과 메시의 반 크기다(cm). make_surface_trace.py의 CELL과 같다.
constexpr double TraceCellSize = 1000.0;
constexpr double TraceHalfSize = 50.0;
// 100 km 떨어진 칸이다.
constexpr uint32 TraceFarCell = 10000;
// 아직 없는 텍스처의 하나뿐인 픽셀이다. 채널이 물리 재질 출력 셋의 값이고 B가 가장 크다.
constexpr uint8 TracePixel[4] = {51, 102, 204, 255};
constexpr float TraceTime = 0.5f;
constexpr float TraceEarlyTime = 0.25f;
constexpr float TraceDeltaTime = 1.0f / 64.0f;
constexpr double TraceSkinLift = 40.0;
constexpr double TraceSplineRise = 40.0;
constexpr double TraceGroupOffset = 200.0;
constexpr uint32 TraceGroupSlots = 3;
constexpr int32 TraceViewSize = 64;
constexpr uint32 TraceViewCount = 2;
constexpr uint32 TraceMaxDraws = 2;
constexpr uint32 TraceNoSection = 7;

// 결과를 기다리는 횟수와 간격이다(장치가 끝낸 뒤라 대개 첫 번에 온다).
constexpr uint32 TraceWaitAttempts = 200;
constexpr uint32 TraceWaitMilliseconds = 5;

// 렌더러에 더하는 머티리얼이다. 값이 렌더러 id의 slot이다. 출력의 번호는 1부터 적는다.
enum class TraceMaterial : uint32 {
    // 칸 가운데에서 잰 자리 (x, y)가 출력 1과 2의 값이고, 3은 다시 x다(같은 값이면 앞이 답이다).
    Cell,
    // 메시의 x ≥ 0만 남는다. 출력 2가 답이다.
    Masked,
    // 시간 × 100 cm만큼 위로 움직인다. 출력 2가 답이다.
    Moving,
    // 텍스처의 R, G, B가 출력 1, 2, 3이다.
    Textured,
    // 출력이 없는 엔진 기본 머티리얼이다.
    Plain,
    Count
};

constexpr uint32 TraceMaterialCount = static_cast<uint32>(TraceMaterial::Count);
// TraceMaterial 순이다. 엔진 기본 머티리얼은 부르는 쪽이 준다.
constexpr const char* TraceMaterialPaths[] = {
    "/Game/SurfaceTrace/M_SurfaceTraceCell", "/Game/SurfaceTrace/M_SurfaceTraceMasked",
    "/Game/SurfaceTrace/M_SurfaceTraceMoving", "/Game/SurfaceTrace/M_SurfaceTraceTextured"};
static_assert(sizeof(TraceMaterialPaths) / sizeof(TraceMaterialPaths[0]) == TraceMaterialCount - 1,
              "TraceMaterialPaths lists every material but the engine default material");

enum class TraceMesh : uint32 {
    Plane,
    // 삼각형 하나가 섹션 하나다. 섹션 0은 y < x, 1은 y > x다.
    Split,
    // 본 하나에 모두 붙은 plane이다.
    Skinned,
    // 정점 버퍼가 끝까지 오지 않는다.
    Late,
    Count
};

constexpr uint32 TraceMeshCount = static_cast<uint32>(TraceMesh::Count);

// 장면의 물체다. 값이 인스턴스의 slot이다.
enum class TraceObject : uint32 {
    Floor,
    MaskedPlane,
    Mirrored,
    StackLow,
    StackHigh,
    Sections,
    Moving,
    Far,
    Group,
    Spline,
    SplineFloor,
    Skinned,
    SkinnedFloor,
    Hidden,
    HiddenFloor,
    Late,
    Textured,
    Plain,
    Count
};

constexpr uint32 TraceObjectCount = static_cast<uint32>(TraceObject::Count);

struct TraceObjectDesc {
    TraceObject object;
    uint32 cell;
    double height;
    TraceMesh mesh;
    // 섹션 0과 1의 머티리얼이다(섹션이 하나면 첫째만 쓴다).
    TraceMaterial materials[2];
};

// TraceObject 순이다.
constexpr TraceObjectDesc TraceObjects[] = {
    {TraceObject::Floor, 0, 0.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::MaskedPlane,
     0,
     10.0,
     TraceMesh::Plane,
     {TraceMaterial::Masked, TraceMaterial::Masked}},
    {TraceObject::Mirrored,
     1,
     0.0,
     TraceMesh::Plane,
     {TraceMaterial::Masked, TraceMaterial::Masked}},
    {TraceObject::StackLow, 2, 0.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::StackHigh, 2, 1.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Sections, 3, 0.0, TraceMesh::Split, {TraceMaterial::Masked, TraceMaterial::Cell}},
    {TraceObject::Moving, 4, 0.0, TraceMesh::Plane, {TraceMaterial::Moving, TraceMaterial::Moving}},
    {TraceObject::Far,
     TraceFarCell,
     0.0,
     TraceMesh::Plane,
     {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Group, 5, 0.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Spline, 6, 0.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::SplineFloor,
     6,
     10.0,
     TraceMesh::Plane,
     {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Skinned, 7, 0.0, TraceMesh::Skinned, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::SkinnedFloor,
     7,
     20.0,
     TraceMesh::Plane,
     {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Hidden, 8, 10.0, TraceMesh::Plane, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::HiddenFloor,
     8,
     0.0,
     TraceMesh::Plane,
     {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Late, 9, 0.0, TraceMesh::Late, {TraceMaterial::Cell, TraceMaterial::Cell}},
    {TraceObject::Textured,
     10,
     0.0,
     TraceMesh::Plane,
     {TraceMaterial::Textured, TraceMaterial::Textured}},
    {TraceObject::Plain, 11, 0.0, TraceMesh::Plane, {TraceMaterial::Plain, TraceMaterial::Plain}},
};
static_assert(sizeof(TraceObjects) / sizeof(TraceObjects[0]) == TraceObjectCount,
              "TraceObjects lists every object");

// 광선의 방향이다.
enum class TraceDirection : uint8 {
    Down,
    Up,
    // (0.6, 0, -0.8)이다.
    Slanted
};

struct TraceDraw {
    TraceObject object = TraceObject::Floor;
    uint32 section = 0;
};

// 기대하는 답이다. draw가 음수면 맞지 않은 것이다.
struct TraceWanted {
    ErrorCode error = ErrorCode::None;
    int32 draw = -1;
    uint32 output = 0;
};

struct TraceCase {
    const char* name;
    // draws[0]의 칸 가운데에서 잰 시작점이다(cm).
    double start[3];
    TraceDirection direction;
    double maxDistance;
    uint32 drawCount;
    TraceDraw draws[TraceMaxDraws];
    TraceWanted wanted;
    float time = TraceTime;
};

constexpr TraceWanted TraceHit(int32 draw, uint32 output) noexcept {
    return TraceWanted{ErrorCode::None, draw, output};
}

constexpr TraceWanted TraceMiss() noexcept {
    return TraceWanted{};
}

constexpr TraceWanted TraceFail(ErrorCode error) noexcept {
    return TraceWanted{error, -1, 0};
}

constexpr TraceDirection TraceDown = TraceDirection::Down;
constexpr TraceDirection TraceUp = TraceDirection::Up;

constexpr TraceCase TraceCases[] = {
    // 가장 큰 출력. x와 y가 같은 값인 셋째 출력은 답이 되지 않는다.
    {"x is largest", {20, 10, 50}, TraceDown, 100, 1, {{TraceObject::Floor}}, TraceHit(0, 1)},
    {"y is largest", {10, 20, 50}, TraceDown, 100, 1, {{TraceObject::Floor}}, TraceHit(0, 2)},
    {"no positive output",
     {-20, -10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Floor}},
     TraceHit(0, 0)},
    // 시작점에서 50 cm를 가면 (20, 10, 0)이다.
    {"slanted",
     {-10, 10, 40},
     TraceDirection::Slanted,
     100,
     1,
     {{TraceObject::Floor}},
     TraceHit(0, 1)},
    {"back side", {20, 10, -50}, TraceUp, 100, 1, {{TraceObject::Floor}}, TraceHit(0, 1)},
    {"beside the mesh", {60, 10, 50}, TraceDown, 100, 1, {{TraceObject::Floor}}, TraceMiss()},
    // 광선의 양 끝. 앞뒤 1 cm까지 답이다.
    {"start on the surface",
     {20, 10, 0},
     TraceDown,
     100,
     1,
     {{TraceObject::Floor}},
     TraceHit(0, 1)},
    {"start 0.5 cm past",
     {20, 10, -0.5},
     TraceDown,
     100,
     1,
     {{TraceObject::Floor}},
     TraceHit(0, 1)},
    {"start 2 cm past", {20, 10, -2}, TraceDown, 100, 1, {{TraceObject::Floor}}, TraceMiss()},
    {"end on the surface", {20, 10, 50}, TraceDown, 50, 1, {{TraceObject::Floor}}, TraceHit(0, 1)},
    {"end 2 cm before", {20, 10, 50}, TraceDown, 48, 1, {{TraceObject::Floor}}, TraceMiss()},
    // 마스크. 남은 곳은 위의 판이, 구멍은 아래 판이 답이다.
    {"masked in front",
     {20, -10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Floor}, {TraceObject::MaskedPlane}},
     TraceHit(1, 2)},
    {"masked hole",
     {-20, -10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Floor}, {TraceObject::MaskedPlane}},
     TraceHit(0, 0)},
    {"mirrored", {-20, 10, 50}, TraceDown, 100, 1, {{TraceObject::Mirrored}}, TraceHit(0, 2)},
    {"mirrored hole", {20, 10, 50}, TraceDown, 100, 1, {{TraceObject::Mirrored}}, TraceMiss()},
    // 1 cm 떨어진 두 물체. 목록의 순서가 아니라 깊이가 정한다.
    {"near object last",
     {20, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::StackLow}, {TraceObject::StackHigh}},
     TraceHit(1, 1)},
    {"near object first",
     {20, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::StackHigh}, {TraceObject::StackLow}},
     TraceHit(0, 1)},
    {"near object from below",
     {20, 10, -50},
     TraceUp,
     100,
     2,
     {{TraceObject::StackHigh}, {TraceObject::StackLow}},
     TraceHit(1, 1)},
    // 섹션마다 자기 머티리얼로 답한다. 섹션 0의 머티리얼이면 (-20, -10)은 구멍이다.
    {"first section",
     {30, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Sections, 0}, {TraceObject::Sections, 1}},
     TraceHit(0, 2)},
    {"second section",
     {-20, -10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Sections, 0}, {TraceObject::Sections, 1}},
     TraceHit(1, 0)},
    {"sections in reverse",
     {30, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Sections, 1}, {TraceObject::Sections, 0}},
     TraceHit(1, 2)},
    {"a section that is not asked for",
     {30, 10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Sections, 1}},
     TraceMiss()},
    // 시간으로 움직이는 표면. 메시의 상자(z = 0)는 광선의 끝보다 멀다.
    {"moving", {20, 10, 100}, TraceDown, 60, 1, {{TraceObject::Moving}}, TraceHit(0, 2)},
    {"moving past the end", {20, 10, 100}, TraceDown, 40, 1, {{TraceObject::Moving}}, TraceMiss()},
    {"moving at an earlier time",
     {20, 10, 100},
     TraceDown,
     60,
     1,
     {{TraceObject::Moving}},
     TraceMiss(),
     TraceEarlyTime},
    {"100 km away, x", {20, 10, 50}, TraceDown, 100, 1, {{TraceObject::Far}}, TraceHit(0, 1)},
    {"100 km away, y", {10, 20, 50}, TraceDown, 100, 1, {{TraceObject::Far}}, TraceHit(0, 2)},
    // 인스턴스 묶음. 자리 0은 비었고 1과 2가 양옆에 있다.
    {"group slot 1", {-200, 20, 50}, TraceDown, 100, 1, {{TraceObject::Group}}, TraceHit(0, 2)},
    {"group slot 2", {200, 20, 50}, TraceDown, 100, 1, {{TraceObject::Group}}, TraceHit(0, 1)},
    {"group empty slot", {0, 20, 50}, TraceDown, 100, 1, {{TraceObject::Group}}, TraceMiss()},
    // 스플라인은 x = -50에서 50까지 40 cm를 오르고, 판 하나가 10 cm 높이로 가로지른다.
    {"spline above the floor",
     {10, 20, 80},
     TraceDown,
     100,
     2,
     {{TraceObject::Spline}, {TraceObject::SplineFloor}},
     TraceHit(0, 2)},
    {"spline below the floor",
     {-40, 20, 80},
     TraceDown,
     100,
     2,
     {{TraceObject::Spline}, {TraceObject::SplineFloor}},
     TraceHit(1, 2)},
    // 자세는 40 cm 위다. 자세를 쓰지 않으면 20 cm 높이의 판이 가린다.
    {"skinned pose",
     {20, 10, 80},
     TraceDown,
     100,
     2,
     {{TraceObject::SkinnedFloor}, {TraceObject::Skinned}},
     TraceHit(1, 1)},
    {"hidden section in front",
     {20, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Hidden}, {TraceObject::HiddenFloor}},
     TraceHit(1, 1)},
    {"only a hidden section",
     {20, 10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Hidden}},
     TraceMiss()},
    {"texture", {20, 10, 50}, TraceDown, 100, 1, {{TraceObject::Textured}}, TraceHit(0, 3)},
    // 답할 수 없는 요청.
    {"no draws",
     {20, 10, 50},
     TraceDown,
     100,
     0,
     {{TraceObject::Floor}},
     TraceFail(ErrorCode::InvalidArgument)},
    {"unknown instance",
     {20, 10, 50},
     TraceDown,
     100,
     2,
     {{TraceObject::Floor}, {TraceObject::Count}},
     TraceFail(ErrorCode::NotFound)},
    {"unknown section",
     {20, 10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Floor, TraceNoSection}},
     TraceFail(ErrorCode::NotFound)},
    {"no output",
     {20, 10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Plain}},
     TraceFail(ErrorCode::Unsupported)},
    {"mesh that is not there",
     {20, 10, 50},
     TraceDown,
     100,
     1,
     {{TraceObject::Late}},
     TraceFail(ErrorCode::NotReady)},
    // 광선이 상자에 닿지 않으면 메시를 기다리지 않는다.
    {"mesh that is not there, out of reach",
     {20, 10, -2},
     TraceDown,
     100,
     1,
     {{TraceObject::Late}},
     TraceMiss()},
};
constexpr uint32 TraceCaseCount = static_cast<uint32>(sizeof(TraceCases) / sizeof(TraceCases[0]));

uint32 TraceObjectIndex(TraceObject object) noexcept {
    return static_cast<uint32>(object);
}

render::RenderMaterialId TraceMaterialIdOf(TraceMaterial material) noexcept {
    return render::RenderMaterialId{SlotHandle{static_cast<uint32>(material), 1}};
}

render::RenderMeshId TraceMeshIdOf(TraceMesh mesh) noexcept {
    return render::RenderMeshId{SlotHandle{static_cast<uint32>(mesh), 1}};
}

render::RenderInstanceId TraceInstanceIdOf(TraceObject object) noexcept {
    return render::RenderInstanceId{SlotHandle{TraceObjectIndex(object), 1}};
}

Vec3d TraceCellCenter(uint32 cell) noexcept {
    return Vec3d((cell + 0.5) * TraceCellSize, 0.5 * TraceCellSize, 0.0);
}

Vec3d TraceDirectionOf(TraceDirection direction) noexcept {
    switch (direction) {
    case TraceDirection::Up:
        return Vec3d(0.0, 0.0, 1.0);
    case TraceDirection::Slanted:
        return Vec3d(0.6, 0.0, -0.8);
    case TraceDirection::Down:
        break;
    }

    return Vec3d(0.0, 0.0, -1.0);
}

// 쿠킹한 메시처럼 정점 버퍼는 하나다. 정적 메시도 같은 버퍼를 쓰고 본의 값은 읽지 않는다.
struct TraceVertex {
    float position[3];
    float uv[2];
    int8 tangent[4];
    int8 normal[4];
    uint8 bones[4];
    uint8 weights[4];
};

constexpr float TraceHalf = static_cast<float>(TraceHalfSize);
// 법선이 +Z이고 UV는 (x, y)를 0–1로 옮긴 값이다.
constexpr TraceVertex TraceVertices[] = {
    {{-TraceHalf, -TraceHalf, 0}, {0, 0}, {127, 0, 0, 127}, {0, 0, 127, 127}, {}, {255}},
    {{TraceHalf, -TraceHalf, 0}, {1, 0}, {127, 0, 0, 127}, {0, 0, 127, 127}, {}, {255}},
    {{TraceHalf, TraceHalf, 0}, {1, 1}, {127, 0, 0, 127}, {0, 0, 127, 127}, {}, {255}},
    {{-TraceHalf, TraceHalf, 0}, {0, 1}, {127, 0, 0, 127}, {0, 0, 127, 127}, {}, {255}},
};
constexpr uint32 TraceVertexCount = 4;
// 앞의 삼각형은 y < x, 뒤는 y > x다.
constexpr uint16 TraceIndices[] = {0, 1, 2, 0, 2, 3};
constexpr uint32 TraceIndexCount = 6;
constexpr uint32 TraceStaticStreams = 4;
constexpr uint32 TraceSkinnedStreams = 6;
constexpr render::RenderMeshSection TraceWholeSection[] = {{0, TraceIndexCount}};
constexpr render::RenderMeshSection TraceSplitSections[] = {{0, 3}, {3, 3}};

// 요청 하나의 상태다.
struct TraceSent {
    TraceWanted wanted;
    bool received = false;
};

class SurfaceTraceSceneRunner {
public:
    explicit SurfaceTraceSceneRunner(const SurfaceTraceSceneInput& input) noexcept
        : input_(input), pool_(*input.allocator, *input.device), arena_(*input.allocator),
          cache_(*input.allocator, *input.device), scheduler_(*input.allocator),
          renderer_(*input.allocator, MakeDesc(scheduler_)),
          gpu_(*input.allocator, renderer_, input.gpuDesc), leases_(*input.allocator) {
    }

    bool Open() noexcept {
        render::RenderHandleTable& handles = input_.lane->Handles();
        return gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots) &&
               gpu_.InstallMaterialContext(handles) &&
               Reserve(render::RenderResourceKind::Buffer, vertices_) &&
               Reserve(render::RenderResourceKind::Buffer, indices_) &&
               Reserve(render::RenderResourceKind::Buffer, lateVertices_) &&
               Reserve(render::RenderResourceKind::Texture, texture_) && BindMeshBuffers() &&
               LoadMaterials() && MakeGroup();
    }

    bool BindTexture() noexcept {
        graphics::TextureDesc desc;
        desc.width = 1;
        desc.height = 1;
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        auto texture =
            input_.device->CreateTexture(desc, Span<const uint8>(TracePixel, sizeof(TracePixel)));
        if (!texture) {
            printf("    scene SP texture could not be created: %s\n",
                   ErrorCodeName(texture.Error()));
            return false;
        }

        if (!input_.lane->Handles().BindTexture(texture_, texture.Value())) {
            input_.device->Retire(texture.Value());
            return false;
        }

        isTextureBound_ = true;
        return true;
    }

    // 프레임 하나를 그리고 모든 광선의 답을 대조한다. 첫 프레임은 물체를 더한다.
    bool RunFrame(bool hasViews) noexcept {
        render::RendererFramePacket packet;
        packet.scene = SurfaceTraceSceneId;
        if (frame_ == 0) {
            AddScene(packet);
        }

        if (hasViews) {
            AddViews(packet);
        }

        for (uint32 index = 0; index < TraceCaseCount; ++index) {
            AddRequest(index);
        }

        packet.surfaceMaterialTraces =
            Span<const render::RenderSurfaceMaterialTraceRequest>(requests_, TraceCaseCount);
        const bool isDrawn = Draw(packet);
        return Receive() && isDrawn;
    }

    void Close() noexcept {
        Array<render::RenderHandle> closed(*input_.allocator);
        gpu_.Close(*input_.device, closed);
        for (const render::RenderHandle handle : closed) {
            Retire(handle);
        }

        Release(vertices_, areVerticesBound_);
        Release(indices_, areIndicesBound_);
        Release(lateVertices_, false);
        Release(texture_, isTextureBound_);
        leases_.Clear();
    }

private:
    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        return desc;
    }

    // --- 자원 ---

    bool Reserve(render::RenderResourceKind kind, render::RenderHandle& out) noexcept {
        auto handle = input_.lane->Handles().Reserve(kind);
        out = handle ? handle.Value() : render::RenderHandle{};
        return handle.IsOk();
    }

    bool BindBuffer(render::RenderHandle handle, graphics::BufferUsage usage,
                    Span<const uint8> bytes) noexcept {
        graphics::BufferDesc desc;
        desc.size = bytes.Size();
        desc.usage = usage | render::MeshBufferReadUsage;
        auto buffer = input_.device->CreateBuffer(desc, bytes);
        if (!buffer) {
            printf("    scene SP buffer could not be created: %s\n", ErrorCodeName(buffer.Error()));
            return false;
        }

        if (!input_.lane->Handles().BindBuffer(handle, buffer.Value())) {
            input_.device->Retire(buffer.Value());
            return false;
        }

        return true;
    }

    bool BindMeshBuffers() noexcept {
        areVerticesBound_ =
            BindBuffer(vertices_, graphics::BufferUsage::Vertex,
                       Span<const uint8>(reinterpret_cast<const uint8*>(TraceVertices),
                                         sizeof(TraceVertices)));
        areIndicesBound_ = BindBuffer(
            indices_, graphics::BufferUsage::Index,
            Span<const uint8>(reinterpret_cast<const uint8*>(TraceIndices), sizeof(TraceIndices)));
        FillStreams(vertices_, streams_);
        FillStreams(lateVertices_, lateStreams_);
        return areVerticesBound_ && areIndicesBound_;
    }

    static void FillStreams(render::RenderHandle handle,
                            render::RenderVertexStreamDesc (&out)[TraceSkinnedStreams]) noexcept {
        const render::RenderBufferRef buffer{handle.slot};
        constexpr uint32 Stride = sizeof(TraceVertex);
        out[0] = {buffer, offsetof(TraceVertex, position), Stride, graphics::VertexFormat::Float3,
                  render::RenderMeshPositionLocation};
        out[1] = {buffer, offsetof(TraceVertex, tangent), Stride,
                  graphics::VertexFormat::Byte4Snorm, render::RenderMeshTangentLocation};
        out[2] = {buffer, offsetof(TraceVertex, normal), Stride, graphics::VertexFormat::Byte4Snorm,
                  render::RenderMeshNormalLocation};
        out[3] = {buffer, offsetof(TraceVertex, uv), Stride, graphics::VertexFormat::Float2,
                  render::RenderMeshFirstTexCoordLocation};
        out[4] = {buffer, offsetof(TraceVertex, bones), Stride, graphics::VertexFormat::UByte4,
                  render::RenderMeshBoneIndicesLocation};
        out[5] = {buffer, offsetof(TraceVertex, weights), Stride,
                  graphics::VertexFormat::UByte4Unorm, render::RenderMeshBoneWeightsLocation};
    }

    // 쿠킹한 머티리얼을 읽어 렌더러에 더할 것을 채운다. 읽은 것은 Close까지 쥔다.
    bool LoadMaterials() noexcept {
        bool ok = true;
        for (uint32 index = 0; index + 1 < TraceMaterialCount; ++index) {
            const Material* const material = LoadMaterial(TraceMaterialPaths[index]);
            const uint32 images = index == static_cast<uint32>(TraceMaterial::Textured) ? 1 : 0;
            if (material == nullptr || material->referencedTextures.Size() != images ||
                !material->parameterCollections.IsEmpty()) {
                printf("    scene SP material %s is missing or has unexpected references\n",
                       TraceMaterialPaths[index]);
                ok = false;
                continue;
            }

            render::RenderMaterialDesc& desc = materials_[index].desc;
            desc.parameters = material->parameters.View();
            desc.artifacts = material->artifacts.View();
            desc.formatArtifacts = material->formatArtifacts.View();
            desc.referencedTextureCount = images;
            desc.textures = Span<const render::RenderTextureRef>(&image_, images);
            desc.textureExtents = Span<const render::RenderTextureExtent>(&imageExtent_, images);
        }

        image_ = render::RenderTextureRef{texture_.slot};
        imageExtent_ = render::RenderTextureExtent{1, 1, 1};
        materials_[TraceMaterialCount - 1].desc = input_.defaultMaterial;
        for (uint32 index = 0; index < TraceMaterialCount; ++index) {
            materials_[index].id = TraceMaterialIdOf(static_cast<TraceMaterial>(index));
        }

        return ok;
    }

    const Material* LoadMaterial(const char* path) noexcept {
        AssetRequest request;
        request.expectedType = GeneratedType<Material>::Id();
        for (const CookedManifestEntry& entry : input_.manifest->entries) {
            if (entry.pathHint.View() == StringView(path)) {
                request.id = entry.asset;
            }
        }

        if (request.id.IsNull()) {
            return nullptr;
        }

        auto lease = input_.assets->LoadBlocking(request, "MaterialSceneSurfaceTrace");
        if (!lease || !leases_.TryPushBack(Move(lease.Value()))) {
            return nullptr;
        }

        const Material* material = nullptr;
        (void)input_.assets->With(leases_[leases_.Size() - 1], [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = input_.assets->Registry();
            auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
            auto value =
                resolved ? resolved.Value().Get() : Result<Material*>::Failure(resolved.Error());
            material = value ? value.Value() : nullptr;
        });
        return material;
    }

    // 자리 0은 비었고(변환은 묶음의 가운데), 1과 2는 X로 200 cm씩 떨어져 있다.
    bool MakeGroup() noexcept {
        auto created =
            SharedPtr<render::RenderInstancePayload>::TryMake(*input_.allocator, *input_.allocator);
        if (!created) {
            return false;
        }

        render::RenderInstancePayload& payload = *created.Value();
        constexpr uint64 Occupied = (uint64{1} << 1) | (uint64{1} << 2);
        if (!payload.transforms.TryResize(TraceGroupSlots) ||
            !payload.randoms.TryResize(TraceGroupSlots) ||
            !payload.occupied.TryPushBack(uint64{Occupied})) {
            return false;
        }

        payload.transforms[1].columns[0][3] = static_cast<float>(-TraceGroupOffset);
        payload.transforms[2].columns[0][3] = static_cast<float>(TraceGroupOffset);
        group_.id = TraceInstanceIdOf(TraceObject::Group);
        group_.values.slotCount = TraceGroupSlots;
        group_.all = Move(created.Value());
        group_.allFlags = static_cast<uint8>(render::RenderInstanceSlotReset);
        group_.allGeneration = 1;
        return true;
    }

    // --- packet ---

    void AddMeshes() noexcept {
        for (uint32 index = 0; index < TraceMeshCount; ++index) {
            const TraceMesh mesh = static_cast<TraceMesh>(index);
            const bool isSkinned = mesh == TraceMesh::Skinned;
            render::RenderMeshAdd& add = meshes_[index];
            add.id = TraceMeshIdOf(mesh);
            add.desc.streams = Span<const render::RenderVertexStreamDesc>(
                mesh == TraceMesh::Late ? lateStreams_ : streams_,
                isSkinned ? TraceSkinnedStreams : TraceStaticStreams);
            add.desc.indices.buffer = render::RenderBufferRef{indices_.slot};
            add.desc.sections = mesh == TraceMesh::Split
                                    ? Span<const render::RenderMeshSection>(TraceSplitSections, 2)
                                    : Span<const render::RenderMeshSection>(TraceWholeSection, 1);
            // skinned 메시의 상자는 자세가 움직이는 곳까지 덮는다.
            const double height = isSkinned ? TraceSkinLift : 0.0;
            add.desc.bounds.extent = Vec3d(TraceHalfSize, TraceHalfSize, height);
            add.desc.bounds.sphereRadius = add.desc.bounds.extent.Length();
            add.desc.texCoordCount = 1;
            add.desc.vertexCount = TraceVertexCount;
            add.desc.boneCount = isSkinned ? 1 : 0;
            add.desc.influencesPerVertex = isSkinned ? render::RenderMeshInfluencesLow : 0;
        }
    }

    // 메시를 X 축으로 곧게 두고 끝을 TraceSplineRise만큼 올린다.
    static void FillSpline(render::RenderInstanceDesc& desc) noexcept {
        constexpr float Rise = static_cast<float>(TraceSplineRise);
        desc.kind = render::RenderInstanceKind::SplineMesh;
        desc.splineMesh.startPosition = Vec3(-TraceHalf, 0.0f, 0.0f);
        desc.splineMesh.endPosition = Vec3(TraceHalf, 0.0f, Rise);
        desc.splineMesh.startTangent = Vec3(2.0f * TraceHalf, 0.0f, Rise);
        desc.splineMesh.endTangent = desc.splineMesh.startTangent;
        desc.splineMesh.meshLow = -TraceHalf;
        desc.splineMesh.meshRange = 2.0f * TraceHalf;
        desc.localBounds.center = Vec3d(0.0, 0.0, 0.5 * TraceSplineRise);
        desc.localBounds.extent = Vec3d(TraceHalfSize, TraceHalfSize, 0.5 * TraceSplineRise);
        desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    }

    void AddInstances() noexcept {
        for (uint32 index = 0; index < TraceObjectCount; ++index) {
            const TraceObjectDesc& object = TraceObjects[index];
            const uint32 sections = object.mesh == TraceMesh::Split ? 2 : 1;
            for (uint32 section = 0; section < sections; ++section) {
                sectionMaterials_[index][section] = TraceMaterialIdOf(object.materials[section]);
            }

            const Vec3d location = TraceCellCenter(object.cell) + Vec3d(0.0, 0.0, object.height);
            render::RenderInstanceAdd& add = instances_[index];
            add.id = TraceInstanceIdOf(object.object);
            add.desc.mesh = TraceMeshIdOf(object.mesh);
            add.desc.localToWorld = Mat4d::Translation(location);
            add.desc.actorWorldPosition = location;
            add.desc.flags = render::RenderInstanceVisible;
            add.desc.sectionMaterials =
                Span<const render::RenderMaterialId>(sectionMaterials_[index], sections);
        }

        instances_[TraceObjectIndex(TraceObject::Mirrored)].desc.localToWorld =
            Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
            instances_[TraceObjectIndex(TraceObject::Mirrored)].desc.localToWorld;
        instances_[TraceObjectIndex(TraceObject::Group)].desc.kind =
            render::RenderInstanceKind::InstancedStaticMesh;
        instances_[TraceObjectIndex(TraceObject::Skinned)].desc.kind =
            render::RenderInstanceKind::SkinnedMesh;
        instances_[TraceObjectIndex(TraceObject::Hidden)].desc.sectionStates =
            Span<const uint8>(&hiddenSection_, 1);
        FillSpline(instances_[TraceObjectIndex(TraceObject::Spline)].desc);
    }

    void AddScene(render::RendererFramePacket& packet) noexcept {
        AddMeshes();
        AddInstances();
        for (uint32 axis = 0; axis < 3; ++axis) {
            bone_.columns[axis][axis] = 1.0f;
        }

        bone_.columns[2][3] = static_cast<float>(TraceSkinLift);
        pose_.id = TraceInstanceIdOf(TraceObject::Skinned);
        pose_.bones = Span<const render::RenderSkinBone>(&bone_, 1);
        pose_.teleport = true;
        packet.changes.materialAdds =
            Span<const render::RenderMaterialAdd>(materials_, TraceMaterialCount);
        packet.changes.engineDefaultMaterial = TraceMaterialIdOf(TraceMaterial::Plain);
        packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshes_, TraceMeshCount);
        packet.changes.adds = Span<const render::RenderInstanceAdd>(instances_, TraceObjectCount);
        packet.changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&group_, 1);
        packet.changes.skinPoses = Span<const render::RenderSkinPose>(&pose_, 1);
    }

    // 첫 칸을 -X로 보는 view 둘이다. 다른 칸은 모두 카메라 뒤(+X)에 있어 화면 밖이다.
    void AddViews(render::RendererFramePacket& packet) noexcept {
        constexpr render::RenderPath Paths[TraceViewCount] = {render::RenderPath::ForwardPlus,
                                                              render::RenderPath::Deferred};
        for (uint32 index = 0; index < TraceViewCount; ++index) {
            render::ViewDesc& view = views_[index];
            view = render::ViewDesc{};
            view.id = render::ViewId{SlotHandle{index, 1}};
            view.cameraLocation = TraceCellCenter(0) + Vec3d(200.0, 0.0, 30.0);
            view.cameraRotation = Rotator<double>(0.0, 180.0, 0.0);
            view.renderSize = IntVec2(TraceViewSize, TraceViewSize);
            view.bufferSize = view.renderSize;
            view.renderPath = Paths[index];
            view.post.antiAliasing = render::AntiAliasingMethod::None;
            view.post.ambientOcclusionIntensity = 0.0f;
            view.post.screenSpaceReflectionIntensity = 0.0f;
        }

        packet.views = Span<const render::ViewDesc>(views_, TraceViewCount);
    }

    void AddRequest(uint32 index) noexcept {
        const TraceCase& test = TraceCases[index];
        const Vec3d center =
            TraceCellCenter(TraceObjects[TraceObjectIndex(test.draws[0].object)].cell);
        for (uint32 draw = 0; draw < test.drawCount; ++draw) {
            draws_[index][draw] = render::RenderSurfaceTraceDraw{
                TraceInstanceIdOf(test.draws[draw].object), test.draws[draw].section};
        }

        render::RenderSurfaceMaterialTraceRequest& request = requests_[index];
        request = render::RenderSurfaceMaterialTraceRequest{};
        request.request = nextNumber_++;
        request.start = center + Vec3d(test.start[0], test.start[1], test.start[2]);
        request.direction = TraceDirectionOf(test.direction);
        request.maxDistance = test.maxDistance;
        request.draws =
            Span<const render::RenderSurfaceTraceDraw>(draws_[index], usize{test.drawCount});
        request.time = test.time;
        request.realTime = 2.0f * test.time;
        request.deltaTime = TraceDeltaTime;
        request.realDeltaTime = 2.0f * TraceDeltaTime;
        TraceSent& sent = sent_[index];
        sent.received = false;
        const bool isWaiting = test.draws[0].object == TraceObject::Textured && !isTextureBound_;
        sent.wanted = isWaiting ? TraceFail(ErrorCode::NotReady) : test.wanted;
    }

    // --- 프레임 ---

    bool Draw(const render::RendererFramePacket& packet) noexcept {
        graphics::Device& device = *input_.device;
        render::RenderHandleTable& handles = input_.lane->Handles();
        ++frame_;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        Array<render::RenderHandle> retired(*input_.allocator);
        bool ok = false;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(*input_.allocator);
            ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
                 gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                     .IsOk() &&
                 outputs.Size() == packet.views.Size();
            // view의 색은 보지 않지만 pass가 남게 내보낸다.
            for (usize index = 0; ok && index < outputs.Size(); ++index) {
                auto color = outputs[index].sceneColor.IsNull()
                                 ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                 : graph.ExportTexture(outputs[index].sceneColor);
                ok = color.IsOk() && retired.TryPushBack(color.Value());
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene SP graph error: %.*s\n",
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        // 렌더 lane 처리기(RendererLaneScenes)가 프레임 끝에 하는 일이다.
        gpu_.PostSurfaceTraceReadbacks(
            *input_.lane, ok, Span<const render::RendererFramePacket>(&packet, 1), retired);
        ok = device.WaitIdle().IsOk() && ok;
        for (const render::RenderHandle handle : retired) {
            Retire(handle);
        }

        return ok;
    }

    // 요청마다 결과가 하나씩 오고 기대와 같은지 본다.
    bool Receive() noexcept {
        Array<render::RenderNotice> notices(*input_.allocator);
        uint32 count = 0;
        bool ok = true;
        for (uint32 attempt = 0; attempt < TraceWaitAttempts && count < TraceCaseCount; ++attempt) {
            if (attempt != 0) {
                platform::SleepFor(TraceWaitMilliseconds);
            }

            notices.Clear();
            if (!input_.lane->Drain(render::RenderDrainReason::Test) ||
                !input_.lane->Notices().TakeAll(notices)) {
                return false;
            }

            for (const render::RenderNotice& notice : notices) {
                render::SurfaceMaterialTraceTag tag;
                if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
                    !render::DecodeSurfaceMaterialTraceTag(notice.value, tag)) {
                    continue;
                }

                auto blob = input_.lane->TakeReadback(notice.frame);
                const bool isWhole = blob && notice.error == ErrorCode::None;
                ok =
                    Accept(tag, isWhole ? blob.Value().View() : Span<const uint8>(), isWhole) && ok;
                ++count;
            }
        }

        if (count != TraceCaseCount) {
            printf("    scene SP got %u results for %u requests\n", count, TraceCaseCount);
        }

        return ok && count == TraceCaseCount;
    }

    bool Accept(const render::SurfaceMaterialTraceTag& tag, Span<const uint8> pixel,
                bool isWhole) noexcept {
        const uint32 index = tag.request - requests_[0].request;
        if (index >= TraceCaseCount || !isWhole) {
            printf("    scene SP got a result for an unknown request or lost a readback\n");
            return false;
        }

        TraceSent& sent = sent_[index];
        const TraceWanted& wanted = sent.wanted;
        bool isSame = !sent.received && tag.error == wanted.error;
        sent.received = true;
        render::SurfaceMaterialTraceAnswer answer;
        if (tag.error == ErrorCode::None) {
            auto decoded = render::DecodeSurfaceMaterialTrace(pixel);
            const uint32 draw = wanted.draw < 0 ? 0 : static_cast<uint32>(wanted.draw);
            answer = decoded ? decoded.Value() : answer;
            isSame = isSame && decoded && answer.hit == (wanted.draw >= 0) && answer.draw == draw &&
                     answer.output == wanted.output;
        }

        if (!isSame) {
            printf("    scene SP frame %llu ray \"%s\": %s, hit %d, draw %u, output %u; expected "
                   "%s, hit %d, draw %d, output %u\n",
                   static_cast<unsigned long long>(frame_), TraceCases[index].name,
                   ErrorCodeName(tag.error), answer.hit ? 1 : 0, answer.draw, answer.output,
                   ErrorCodeName(wanted.error), wanted.draw >= 0 ? 1 : 0, wanted.draw,
                   wanted.output);
        }

        return isSame;
    }

    // --- 정리 ---

    // 자원을 잇지 못한 예약은 놓을 장치 자원이 없다.
    void Release(render::RenderHandle handle, bool isBound) noexcept {
        if (isBound) {
            Retire(handle);
        } else if (!handle.IsNull() && input_.lane->Handles().BeginRetire(handle)) {
            (void)input_.lane->Handles().Remove(handle);
        }
    }

    void Retire(render::RenderHandle handle) noexcept {
        auto retired = handle.IsNull()
                           ? Result<render::RenderHandleTable::RetiredResource>::Failure(
                                 ErrorCode::StaleHandle)
                           : input_.lane->Handles().BeginRetire(handle);
        if (!retired) {
            return;
        }

        render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
        if (!input_.removals->TryPushBack(handle)) {
            printf("    scene SP could not record a retired render handle\n");
        }
    }

    const SurfaceTraceSceneInput& input_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    Array<AssetLease> leases_;
    render::RenderHandle vertices_;
    render::RenderHandle indices_;
    // 끝까지 잇지 않는 정점 버퍼다.
    render::RenderHandle lateVertices_;
    render::RenderHandle texture_;
    bool areVerticesBound_ = false;
    bool areIndicesBound_ = false;
    bool isTextureBound_ = false;
    render::RenderVertexStreamDesc streams_[TraceSkinnedStreams];
    render::RenderVertexStreamDesc lateStreams_[TraceSkinnedStreams];
    render::RenderMaterialAdd materials_[TraceMaterialCount];
    render::RenderTextureRef image_;
    render::RenderTextureExtent imageExtent_;
    render::RenderMeshAdd meshes_[TraceMeshCount];
    render::RenderInstanceAdd instances_[TraceObjectCount];
    render::RenderMaterialId sectionMaterials_[TraceObjectCount][2];
    render::RenderInstanceGroupUpdate group_;
    render::RenderSkinBone bone_;
    render::RenderSkinPose pose_;
    uint8 hiddenSection_ = render::RenderSectionHidden;
    render::ViewDesc views_[TraceViewCount];
    render::RenderSurfaceTraceDraw draws_[TraceCaseCount][TraceMaxDraws];
    render::RenderSurfaceMaterialTraceRequest requests_[TraceCaseCount];
    TraceSent sent_[TraceCaseCount];
    uint32 nextNumber_ = 1;
    uint64 frame_ = 0;
};

} // namespace

void RunSurfaceTraceScene(const SurfaceTraceSceneInput& input,
                          void (*check)(bool, const char*) noexcept) noexcept {
    printf("  scene SP\n");
    SurfaceTraceSceneRunner runner(input);
    const bool isOpen = runner.Open();
    check(isOpen, "scene SP opens its renderer, meshes and materials");
    if (isOpen) {
        check(runner.RunFrame(false),
              "scene SP traces find the physical material outputs of a scene without a view, and a "
              "surface whose texture is not there yet is not ready");
        const bool isBound = runner.BindTexture();
        check(isBound && runner.RunFrame(true),
              "scene SP traces give the same answers in a frame with views");
        check(isBound && runner.RunFrame(false),
              "scene SP traces give the same answers in a later frame without a view");
    }

    runner.Close();
}

} // namespace sandbox
