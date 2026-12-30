#include "AccelerationStructureSelfTest.h"
#include "SandboxShaders.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/AccelerationStructure.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <stdio.h>

// 본문은 rocks 안 이름 공간에 둔다(유니티 묶음 모호성 — PixelStorageSelfTest.cpp와 같다).
namespace rocks::acceleration_structure_self_test {

namespace {

using namespace rocks::graphics;

uint32 structureFailures = 0;
const char* structureBackendName = "";

void StructureCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++structureFailures;
        printf("  [FAIL] %s acceleration structures: %s\n", structureBackendName, what);
    }
}

void PrintStructureError(Device& device) noexcept {
    printf("    device error: %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

template <typename T, usize Count>
Span<const uint8> BytesOf(const T (&values)[Count]) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values), sizeof(values));
}

// --- 장면 ---
//
// 사각형(index 있음, 정점 16 byte)은 xy 평면의 한 변 2인 정사각형이다. 판(index 없음)은 직각
// 삼각형 구획 둘이고 둘째는 비불투명이다. 두 모양 모두 +Z를 보는 광선에서 반시계 방향이다.

// 정점의 넷째 값은 간격을 채울 뿐 읽지 않는다.
constexpr float QuadVertices[4][4] = {{-1.0f, -1.0f, 0.0f, 99.0f},
                                      {1.0f, -1.0f, 0.0f, 99.0f},
                                      {1.0f, 1.0f, 0.0f, 99.0f},
                                      {-1.0f, 1.0f, 0.0f, 99.0f}};
// 갱신 뒤의 위치다. +Z로 3만큼 옮긴다.
constexpr float QuadOffset = 3.0f;
constexpr uint16 QuadIndices[6] = {0, 1, 2, 0, 2, 3};
constexpr float PanelVertices[6][3] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                                       {2.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 0.0f}};
constexpr uint32 InstanceCount = 3;

// AccelerationStructure.rsf TestRay의 거울이다.
struct TestRay {
    float origin[3] = {};
    float maxDistance = 0.0f;
    float direction[3] = {};
    uint32 maskAndAccept = 0;
};

static_assert(sizeof(TestRay) == 32, "TestRay mirrors AccelerationStructure.rsf");

// 광선 하나의 결과다(AccelerationStructure.rsf Hits의 uint4 둘).
struct TestHit {
    uint32 hit = 0;
    float distance = 0.0f;
    uint32 instanceId = 0;
    uint32 geometry = 0;
    uint32 primitive = 0;
    uint32 frontFace = 0;
    // 마지막 비불투명 후보의 구획 번호 + 1이다. 후보가 없었으면 0이다.
    uint32 candidate = 0;
    // 1/256 단위의 무게 둘이다(아래 16 bit가 x).
    uint32 barycentrics = 0;
};

static_assert(sizeof(TestHit) == 32, "TestHit mirrors AccelerationStructure.rsf");

constexpr uint32 AcceptCandidate = 0x100;
constexpr uint32 AllInstances = 0xff;
constexpr uint32 RayCount = 8;

constexpr TestRay Rays[RayCount] = {
    // 사각형의 첫 삼각형을 뒷면에서 맞는다.
    {{0.5f, -0.5f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, AllInstances},
    // 반대쪽에서 둘째 삼각형을 앞면으로 맞는다.
    {{-0.5f, 0.5f, 15.0f}, 100.0f, {0.0f, 0.0f, -1.0f}, AllInstances},
    // 광선이 사각형 앞에서 끝난다.
    {{0.5f, -0.5f, 0.0f}, 9.0f, {0.0f, 0.0f, 1.0f}, AllInstances},
    // xy를 두 배로 늘리고 앞면을 뒤집은 인스턴스다.
    {{11.0f, -1.0f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, AllInstances},
    // 같은 광선이지만 그 인스턴스의 mask와 겹치지 않는다.
    {{11.0f, -1.0f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, 0x01},
    // 판의 불투명 구획이다.
    {{20.25f, 0.125f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, AllInstances},
    // 판의 비불투명 구획이다: 후보를 받으면 맞고, 받지 않으면 지나간다.
    {{22.25f, 0.125f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, AllInstances | AcceptCandidate},
    {{22.25f, 0.125f, 0.0f}, 100.0f, {0.0f, 0.0f, 1.0f}, AllInstances}};

constexpr uint32 Weights(uint32 x, uint32 y) noexcept {
    return x | (y << 16);
}

// quadOffset은 사각형 정점의 z다(갱신 앞 0, 뒤 QuadOffset).
void ExpectedHits(float quadOffset, TestHit (&hits)[RayCount]) noexcept {
    hits[0] = {1, 10.0f + quadOffset, 100, 5, 0, 0, 0, Weights(128, 64)};
    // 둘째 삼각형은 정점 0·2·3이다.
    hits[1] = {1, 5.0f - quadOffset, 100, 5, 1, 1, 0, Weights(64, 128)};
    hits[2] = {0, 9.0f, 0, 0, 0, 0, 0, 0};
    hits[3] = {1, 20.0f + quadOffset, 200, 7, 0, 1, 0, Weights(128, 64)};
    hits[4] = {0, 100.0f, 0, 0, 0, 0, 0, 0};
    hits[5] = {1, 5.0f, 300, 9, 0, 0, 0, Weights(64, 32)};
    hits[6] = {1, 5.0f, 300, 10, 0, 0, 11, Weights(64, 32)};
    hits[7] = {0, 100.0f, 0, 0, 0, 0, 11, 0};
}

struct StructureScene {
    BufferHandle quadVertices;
    BufferHandle quadIndices;
    BufferHandle panelVertices;
    BufferHandle instances;
    BufferHandle rays;
    BufferHandle hits;
    // BLAS 둘이 한 버퍼를 나눠 쓴다.
    BufferHandle bottomStorage;
    BufferHandle topStorage;
    BufferHandle scratch;
    BufferViewHandle quad;
    BufferViewHandle panel;
    BufferViewHandle top;
    BufferViewHandle raysRead;
    BufferViewHandle hitsWrite;
    PipelineHandle trace;
    uint64 panelScratchOffset = 0;
    RayTriangleGeometry quadGeometry[1];
    RayTriangleGeometry panelGeometry[2];
};

constexpr AccelerationStructureBuildFlags QuadFlags =
    AccelerationStructureBuildFlags::PreferFastBuild | AccelerationStructureBuildFlags::AllowUpdate;
constexpr AccelerationStructureBuildFlags PanelFlags =
    AccelerationStructureBuildFlags::PreferFastTrace;

// 실패하면 null을 돌려준다(부르는 쪽이 모아서 확인한다).
BufferHandle MakeBuffer(Device& device, uint64 size, BufferUsage usage, uint32 stride,
                        Span<const uint8> data) noexcept {
    BufferDesc desc;
    desc.size = size;
    desc.usage = usage;
    desc.stride = stride;
    auto created = device.CreateBuffer(desc, data);
    if (!created) {
        PrintStructureError(device);
    }

    return created ? created.Value() : BufferHandle{};
}

BufferViewHandle MakeStructureView(Device& device, BufferHandle storage, uint64 offset,
                                   uint64 bytes, AccelerationStructureLevel level) noexcept {
    BufferViewDesc desc;
    desc.kind = BufferViewKind::AccelerationStructure;
    desc.offset = offset;
    desc.elementCount = bytes;
    desc.level = level;
    auto created = device.CreateBufferView(storage, desc);
    if (!created) {
        PrintStructureError(device);
    }

    return created ? created.Value() : BufferViewHandle{};
}

BufferViewHandle MakeStructuredView(Device& device, BufferHandle buffer,
                                    ViewAccess access) noexcept {
    BufferViewDesc desc;
    desc.kind = BufferViewKind::Structured;
    desc.access = access;
    auto created = device.CreateBufferView(buffer, desc);
    return created ? created.Value() : BufferViewHandle{};
}

bool CreateGeometry(Device& device, StructureScene& scene) noexcept {
    constexpr BufferUsage Input = BufferUsage::ShaderRead | BufferUsage::Raw;
    scene.quadVertices = MakeBuffer(device, sizeof(QuadVertices), Input, 0, BytesOf(QuadVertices));
    scene.quadIndices = MakeBuffer(device, sizeof(QuadIndices), Input, 0, BytesOf(QuadIndices));
    scene.panelVertices =
        MakeBuffer(device, sizeof(PanelVertices), Input, 0, BytesOf(PanelVertices));
    RayTriangleGeometry& quad = scene.quadGeometry[0];
    quad.vertices = scene.quadVertices;
    quad.vertexStride = sizeof(QuadVertices[0]);
    quad.vertexCount = 4;
    quad.indices = scene.quadIndices;
    quad.indexFormat = IndexFormat::UInt16;
    quad.triangleCount = 2;
    for (uint32 index = 0; index < 2; ++index) {
        RayTriangleGeometry& panel = scene.panelGeometry[index];
        panel.vertices = scene.panelVertices;
        panel.vertexOffset = static_cast<uint64>(index) * 3 * sizeof(PanelVertices[0]);
        panel.vertexStride = sizeof(PanelVertices[0]);
        panel.vertexCount = 3;
        panel.triangleCount = 1;
        panel.opaque = index == 0;
    }

    const bool created = !scene.quadVertices.IsNull() && !scene.quadIndices.IsNull() &&
                         !scene.panelVertices.IsNull();
    StructureCheck(created, "the geometry buffers are created");
    return created;
}

bool CreateStorage(Device& device, Allocator& allocator, StructureScene& scene) noexcept {
    auto quad = device.QueryBottomLevelSizes(scene.quadGeometry, QuadFlags);
    auto panel = device.QueryBottomLevelSizes(scene.panelGeometry, PanelFlags);
    auto top =
        device.QueryTopLevelSizes(InstanceCount, AccelerationStructureBuildFlags::PreferFastTrace);
    StructureCheck(quad && panel && top, "the build sizes are known");
    if (!quad || !panel || !top) {
        PrintStructureError(device);
        return false;
    }

    const AccelerationStructureSizes& quadSizes = quad.Value();
    const AccelerationStructureSizes& panelSizes = panel.Value();
    const AccelerationStructureSizes& topSizes = top.Value();
    bool aligned = true;
    for (const AccelerationStructureSizes& sizes : {quadSizes, panelSizes, topSizes}) {
        aligned = aligned && sizes.storageBytes != 0 &&
                  sizes.storageBytes % AccelerationStructureAlignment == 0 &&
                  sizes.buildScratchBytes % AccelerationStructureAlignment == 0;
    }

    StructureCheck(aligned, "sizes are multiples of the acceleration structure alignment");
    StructureCheck(panelSizes.updateScratchBytes == 0,
                   "a structure without AllowUpdate has no update scratch size");
    scene.bottomStorage = MakeBuffer(device, quadSizes.storageBytes + panelSizes.storageBytes,
                                     BufferUsage::AccelerationStructure, 0, {});
    scene.topStorage =
        MakeBuffer(device, topSizes.storageBytes, BufferUsage::AccelerationStructure, 0, {});
    // TLAS 빌드는 BLAS 빌드가 쓴 구간을 다시 쓴다(빌드 사이의 순서도 함께 본다).
    scene.panelScratchOffset = quadSizes.buildScratchBytes;
    const uint64 scratchBytes =
        math::Max(math::Max(quadSizes.buildScratchBytes + panelSizes.buildScratchBytes,
                            topSizes.buildScratchBytes),
                  quadSizes.updateScratchBytes);
    Array<uint8> zeros(allocator);
    if (zeros.TryResize(static_cast<usize>(scratchBytes))) {
        platform::MemorySet(zeros.Data(), 0, zeros.Size());
        scene.scratch = MakeBuffer(device, scratchBytes,
                                   BufferUsage::ShaderWrite | BufferUsage::Raw, 0, zeros.View());
    }

    if (scene.bottomStorage.IsNull() || scene.topStorage.IsNull() || scene.scratch.IsNull()) {
        StructureCheck(false, "the storage and scratch buffers are created");
        return false;
    }

    scene.quad = MakeStructureView(device, scene.bottomStorage, 0, quadSizes.storageBytes,
                                   AccelerationStructureLevel::Bottom);
    scene.panel = MakeStructureView(device, scene.bottomStorage, quadSizes.storageBytes,
                                    panelSizes.storageBytes, AccelerationStructureLevel::Bottom);
    scene.top = MakeStructureView(device, scene.topStorage, 0, topSizes.storageBytes,
                                  AccelerationStructureLevel::Top);
    const bool created = !scene.quad.IsNull() && !scene.panel.IsNull() && !scene.top.IsNull();
    StructureCheck(created, "the acceleration structure views are created");
    return created;
}

bool CreateInstances(Device& device, StructureScene& scene) noexcept {
    auto quad = device.GetAccelerationStructureAddress(scene.quad);
    auto panel = device.GetAccelerationStructureAddress(scene.panel);
    StructureCheck(quad && panel && quad.Value() != 0 && panel.Value() != 0 &&
                       quad.Value() != panel.Value(),
                   "each bottom level has its own address");
    if (!quad || !panel) {
        return false;
    }

    RayInstance instances[InstanceCount];
    instances[0].transform[2][3] = 10.0f;
    instances[0].SetId(100, 0xff);
    instances[0].SetHitGroup(5, RayInstanceFlags::None);
    instances[0].blasAddress = quad.Value();
    instances[1].transform[0][0] = 2.0f;
    instances[1].transform[1][1] = 2.0f;
    instances[1].transform[0][3] = 10.0f;
    instances[1].transform[2][3] = 20.0f;
    instances[1].SetId(200, 0x02);
    instances[1].SetHitGroup(7, RayInstanceFlags::FrontCounterClockwise);
    instances[1].blasAddress = quad.Value();
    instances[2].transform[0][3] = 20.0f;
    instances[2].transform[2][3] = 5.0f;
    instances[2].SetId(300, 0xff);
    instances[2].SetHitGroup(9, RayInstanceFlags::None);
    instances[2].blasAddress = panel.Value();
    scene.instances = MakeBuffer(device, sizeof(instances),
                                 BufferUsage::ShaderRead | BufferUsage::Raw, 0, BytesOf(instances));
    scene.rays = MakeBuffer(device, sizeof(Rays), BufferUsage::ShaderRead | BufferUsage::Structured,
                            sizeof(TestRay), BytesOf(Rays));
    constexpr TestHit Empty[RayCount] = {};
    scene.hits =
        MakeBuffer(device, sizeof(Empty),
                   BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Structured, 16,
                   BytesOf(Empty));
    if (scene.instances.IsNull() || scene.rays.IsNull() || scene.hits.IsNull()) {
        StructureCheck(false, "the instance, ray and hit buffers are created");
        return false;
    }

    scene.raysRead = MakeStructuredView(device, scene.rays, ViewAccess::Read);
    scene.hitsWrite = MakeStructuredView(device, scene.hits, ViewAccess::ReadWrite);
    ComputePipelineDesc desc;
    desc.bindings.bufferViews[0] = "RayScene";
    desc.bindings.bufferViews[1] = "Rays";
    desc.bindings.writableBuffers[0] = "Hits";
    auto trace = ::sandbox::shaders::CreateComputePipeline(
        device, ::sandbox::shaders::AccelerationStructureTraceCS, desc);
    scene.trace = trace ? trace.Value() : PipelineHandle{};
    const bool created = trace && !scene.raysRead.IsNull() && !scene.hitsWrite.IsNull();
    StructureCheck(created, "the trace pipeline and its views are created");
    if (!created) {
        PrintStructureError(device);
    }

    return created;
}

void RetireStructureScene(Device& device, const StructureScene& scene) noexcept {
    if (!scene.trace.IsNull()) {
        device.Retire(scene.trace);
    }

    for (const BufferViewHandle view :
         {scene.quad, scene.panel, scene.top, scene.raysRead, scene.hitsWrite}) {
        if (!view.IsNull()) {
            device.Retire(view);
        }
    }

    for (const BufferHandle buffer :
         {scene.quadVertices, scene.quadIndices, scene.panelVertices, scene.instances, scene.rays,
          scene.hits, scene.bottomStorage, scene.topStorage, scene.scratch}) {
        if (!buffer.IsNull()) {
            device.Retire(buffer);
        }
    }
}

// --- 기록과 비교 ---

BottomLevelBuild QuadBuild(const StructureScene& scene, bool update) noexcept {
    BottomLevelBuild build;
    build.destination = scene.quad;
    build.geometry = scene.quadGeometry;
    build.flags = QuadFlags;
    build.scratch = scene.scratch;
    build.update = update;
    return build;
}

BottomLevelBuild PanelBuild(const StructureScene& scene) noexcept {
    BottomLevelBuild build;
    build.destination = scene.panel;
    build.geometry = scene.panelGeometry;
    build.flags = PanelFlags;
    build.scratch = scene.scratch;
    build.scratchOffset = scene.panelScratchOffset;
    return build;
}

// TLAS를 빌드하고 같은 기록에서 추적한다.
void BuildTopAndTrace(CommandContext& commands, const StructureScene& scene) noexcept {
    TopLevelBuild build;
    build.destination = scene.top;
    build.instances = scene.instances;
    build.instanceCount = InstanceCount;
    build.scratch = scene.scratch;
    StructureCheck(commands.BuildTopLevel(build).IsOk(), "the top level builds");
    commands.SetPipeline(scene.trace);
    commands.SetBufferView(0, scene.top);
    commands.SetBufferView(1, scene.raysRead);
    commands.SetWritableBufferView(0, scene.hitsWrite);
    commands.Dispatch(1);
}

bool SameHit(const TestHit& actual, const TestHit& expected) noexcept {
    return actual.hit == expected.hit && math::Abs(actual.distance - expected.distance) <= 0.001f &&
           actual.instanceId == expected.instanceId && actual.geometry == expected.geometry &&
           actual.primitive == expected.primitive && actual.frontFace == expected.frontFace &&
           actual.candidate == expected.candidate && actual.barycentrics == expected.barycentrics;
}

void PrintHit(const char* label, const TestHit& hit) noexcept {
    printf("      %s: hit %u, distance %.4f, instance %u, geometry %u, primitive %u, front %u, "
           "candidate %u, weights %08x\n",
           label, hit.hit, static_cast<double>(hit.distance), hit.instanceId, hit.geometry,
           hit.primitive, hit.frontFace, hit.candidate, hit.barycentrics);
}

void CheckHits(Device& device, Allocator& allocator, const StructureScene& scene, float quadOffset,
               const char* what) noexcept {
    Array<uint8> bytes(allocator);
    TestHit actual[RayCount];
    if (!bytes.TryResize(sizeof(actual)) || !device.ReadBuffer(scene.hits, 0, bytes.View())) {
        StructureCheck(false, "the hits read back");
        return;
    }

    platform::MemoryCopy(actual, bytes.Data(), sizeof(actual));
    TestHit expected[RayCount];
    ExpectedHits(quadOffset, expected);
    uint32 mismatches = 0;
    for (uint32 ray = 0; ray < RayCount; ++ray) {
        if (SameHit(actual[ray], expected[ray])) {
            continue;
        }

        ++mismatches;
        printf("    ray %u\n", ray);
        PrintHit("actual", actual[ray]);
        PrintHit("expected", expected[ray]);
    }

    StructureCheck(mismatches == 0, what);
    printf("    %s acceleration structures: %u rays, %u mismatches (%s)\n", structureBackendName,
           RayCount, mismatches, what);
}

// 기록 중의 거절이다. 거절된 호출은 아무것도 기록하지 않으므로 뒤의 빌드에 영향이 없다.
void CheckRejectedBuilds(CommandContext& commands, const StructureScene& scene) noexcept {
    BottomLevelBuild overlapping[2] = {QuadBuild(scene, false), PanelBuild(scene)};
    overlapping[1].scratchOffset = 0;
    StructureCheck(commands.BuildBottomLevels(overlapping).Error() == ErrorCode::InvalidArgument,
                   "builds that share scratch in one command are rejected");
    const BottomLevelBuild early[1] = {QuadBuild(scene, true)};
    StructureCheck(commands.BuildBottomLevels(early).Error() == ErrorCode::InvalidArgument,
                   "an update before the first build is rejected");
    BottomLevelBuild fixedShape[1] = {PanelBuild(scene)};
    fixedShape[0].update = true;
    StructureCheck(commands.BuildBottomLevels(fixedShape).Error() == ErrorCode::InvalidArgument,
                   "an update without AllowUpdate is rejected");
    BottomLevelBuild wrongLevel[1] = {QuadBuild(scene, false)};
    wrongLevel[0].destination = scene.top;
    StructureCheck(commands.BuildBottomLevels(wrongLevel).Error() == ErrorCode::InvalidArgument,
                   "a bottom level build into a top level view is rejected");
    StructureCheck(commands.BuildBottomLevels({}).IsOk(), "an empty build list succeeds");
}

void RunStructureBuilds(Device& device, Allocator& allocator, StructureScene& scene) noexcept {
    auto frame = device.BeginPass(PassDesc{});
    if (frame) {
        CommandContext& commands = *frame.Value();
        CheckRejectedBuilds(commands, scene);
        const BottomLevelBuild builds[2] = {QuadBuild(scene, false), PanelBuild(scene)};
        StructureCheck(commands.BuildBottomLevels(builds).IsOk(),
                       "two bottom levels build in one command");
        BuildTopAndTrace(commands, scene);
    }

    StructureCheck(frame && device.EndFrame(), "the build frame is submitted");
    CheckHits(device, allocator, scene, 0.0f, "rays hit the built scene");

    // 사각형만 옮기고 제자리에서 고친다. TLAS는 BLAS의 경계 상자를 담으므로 다시 빌드한다.
    float moved[4][4];
    platform::MemoryCopy(moved, QuadVertices, sizeof(moved));
    for (float (&vertex)[4] : moved) {
        vertex[2] += QuadOffset;
    }

    StructureCheck(device.UpdateBuffer(scene.quadVertices, 0, BytesOf(moved)).IsOk(),
                   "the vertices of a built geometry are replaced");
    frame = device.BeginPass(PassDesc{});
    if (frame) {
        CommandContext& commands = *frame.Value();
        const BottomLevelBuild update[1] = {QuadBuild(scene, true)};
        StructureCheck(commands.BuildBottomLevels(update).IsOk(), "the moved geometry updates");
        BuildTopAndTrace(commands, scene);
    }

    StructureCheck(frame && device.EndFrame(), "the update frame is submitted");
    CheckHits(device, allocator, scene, QuadOffset, "rays hit the updated scene");
}

void CheckRejectedQueries(Device& device, Allocator& allocator,
                          const StructureScene& scene) noexcept {
    StructureCheck(device.GetAccelerationStructureAddress(scene.top).Error() ==
                       ErrorCode::InvalidArgument,
                   "a top level has no instance address");
    StructureCheck(device.GetAccelerationStructureAddress(scene.raysRead).Error() ==
                       ErrorCode::InvalidArgument,
                   "a structured view has no instance address");
    StructureCheck(device.GetAccelerationStructureAddress(BufferViewHandle{}).Error() ==
                       ErrorCode::StaleHandle,
                   "a null view has no instance address");
    StructureCheck(device.QueryTopLevelSizes(MaxRayInstanceValue + 1,
                                             AccelerationStructureBuildFlags::PreferFastTrace)
                           .Error() == ErrorCode::InvalidArgument,
                   "a top level past the instance limit is rejected");
    Array<uint8> bytes(allocator);
    StructureCheck(bytes.TryResize(16).IsOk() &&
                       device.ReadBuffer(scene.topStorage, 0, bytes.View()).Error() ==
                           ErrorCode::InvalidArgument,
                   "acceleration structure storage is not read back");
}

void CheckUnsupported(Device& device) noexcept {
    StructureCheck(
        device.QueryTopLevelSizes(1, AccelerationStructureBuildFlags::PreferFastTrace).Error() ==
            ErrorCode::Unsupported,
        "the size query is Unsupported without ray queries");
    StructureCheck(device.GetAccelerationStructureAddress(BufferViewHandle{}).Error() ==
                       ErrorCode::Unsupported,
                   "the address query is Unsupported without ray queries");
    BufferDesc storage;
    storage.size = AccelerationStructureAlignment;
    storage.usage = BufferUsage::AccelerationStructure;
    StructureCheck(device.CreateBuffer(storage, {}).Error() == ErrorCode::Unsupported,
                   "the storage buffer is Unsupported without ray queries");
    auto frame = device.BeginPass(PassDesc{});
    if (frame) {
        StructureCheck(frame.Value()->BuildBottomLevels({}).Error() == ErrorCode::Unsupported,
                       "bottom level builds are Unsupported without ray queries");
        StructureCheck(frame.Value()->BuildTopLevel(TopLevelBuild{}).Error() ==
                           ErrorCode::Unsupported,
                       "top level builds are Unsupported without ray queries");
    }

    StructureCheck(frame && device.EndFrame(), "the frame without ray queries is submitted");
}

} // namespace

uint32 RunChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    structureFailures = 0;
    structureBackendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    if (!device.Caps().features.rayQuery) {
        CheckUnsupported(device);
        printf("    %s acceleration structures: no ray queries on this device, only the rejections "
               "were checked\n",
               name);
    } else {
        StructureScene scene;
        if (CreateGeometry(device, scene) && CreateStorage(device, allocator, scene) &&
            CreateInstances(device, scene)) {
            RunStructureBuilds(device, allocator, scene);
            CheckRejectedQueries(device, allocator, scene);
        }

        StructureCheck(device.WaitIdle().IsOk(), "wait idle");
        RetireStructureScene(device, scene);
    }

    StructureCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return structureFailures;
}

} // namespace rocks::acceleration_structure_self_test

namespace sandbox {

rocks::uint32 RunAccelerationStructureChecks(const char* name, rocks::graphics::Device& device,
                                             rocks::Allocator& allocator) noexcept {
    return rocks::acceleration_structure_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
