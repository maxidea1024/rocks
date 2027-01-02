#include "../../RenderBase/Tests/RecordingDevice.h"
#include "../Private/RendererMaterialDraw.h"
#include "../Private/RendererMeshDraw.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderMeshDesc.h>
#include <Renderer/TerrainGeometryCache.h>
#include <Renderer/TerrainRecordFailure.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <TestSupport/Test.h>
#include <string.h>

// TNR1b3b1 시험이다(Docs/Design/Renderer 45.2.10절): 메시 pass 바깥 자원 판정(heightmap 텍스처·
// 샘플러는 둘 다 바깥, 머티리얼 이름은 머티리얼 판정만 바깥, 장면 자원 이름은 지도),
// FindTerrainBindingSlots(단계마다 자리·없으면 마커), 지형 정점 배치 값, 공유 기하 GPU 캐시(같은 키
// 재사용·다른 키 새로 만듦·LOD 범위·16·32 bit index·크기 오류는 항목 없음·만들기 실패 한 번·
// Release 회수), MeshPassBindingNames slot 8 이름. TNR1b3b2: 지형 그리기 뒤 heightmap 자리 풀기.
using namespace rocks;

namespace terrain_gpu_tests_file {

using render::TerrainGeometryCache;
using render::TerrainGeometryGpu;
using render::testing::RecordingDevice;
using shader::ShaderBindingLayout;
using shader::ShaderBindingResource;
using shader::ShaderResourceKind;

namespace {

const char GeometryFailureTemplate[] =
    "Renderer terrain shared geometry ({Quads} quads, {Subsections} subsections) could not be "
    "created: {Error}; terrain components of that size are not drawn";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TerrainGpuLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 16;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct TerrainGpuLogs {
    TerrainGpuLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TerrainGpuLogCapture capture;
    LogSystem logs;
};

// 자원 하나다. 텍스처는 기본 모양이 Texture2D다(FindTextureSlot은 텍스처 모양만 찾는다).
ShaderBindingResource TerrainGpuResource(
    ShaderResourceKind kind, uint16 slot, const char* name,
    shader::ShaderResourceShape shape = shader::ShaderResourceShape::Texture2D) noexcept {
    ShaderBindingResource resource;
    resource.kind = kind;
    resource.slot = slot;
    resource.name = StringView(name);
    resource.shape =
        kind == ShaderResourceKind::Sampler ? shader::ShaderResourceShape::None : shape;
    return resource;
}

// 장치 CreateBuffer 기록(byte 수)을 순서대로 모은다.
uint32 CreatedBufferBytes(const RecordingDevice& device, uint64* out, uint32 capacity) noexcept {
    uint32 count = 0;
    for (const RecordingDevice::Call& call : device.Calls()) {
        if (call.op == RecordingDevice::Op::CreateBuffer) {
            if (count < capacity) {
                out[count] = call.value;
            }

            ++count;
        }
    }

    return count;
}

// 캐시 항목이 같은 키의 CPU 공유 기하와 같은 형식·LOD 범위를 가졌는가다.
bool MatchesSharedGeometry(const TerrainGeometryGpu& entry, uint32 quads,
                           uint32 subsections) noexcept {
    SystemAllocator allocator;
    render::TerrainSharedGeometry geometry(allocator);
    if (!render::BuildTerrainSharedGeometry(quads, subsections, geometry)) {
        return false;
    }

    const graphics::IndexFormat format =
        geometry.use32BitIndices ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16;
    if (entry.indexFormat != format || entry.lodCount != geometry.lodCount ||
        entry.subsectionSizeQuads != quads || entry.numSubsections != subsections || entry.failed) {
        return false;
    }

    for (uint32 lod = 0; lod < geometry.lodCount; ++lod) {
        if (entry.lods[lod].first != geometry.lods[lod].first ||
            entry.lods[lod].count != geometry.lods[lod].count) {
            return false;
        }
    }

    return true;
}

} // namespace

// heightmap 텍스처·샘플러는 지형 판정과 메시 pass 바깥 판정 모두 바깥이다. 머티리얼 이름은 바깥
// 판정만 바깥이고 장면 자원 이름은 둘 다 아니다(지도로 묶는다).
TEST(Renderer_TerrainExternalResourceJudgement) {
    const ShaderBindingResource heightmap =
        TerrainGpuResource(ShaderResourceKind::SampledTexture, 0, "TerrainHeightmap");
    const ShaderBindingResource sampler =
        TerrainGpuResource(ShaderResourceKind::Sampler, 0, "TerrainHeightmapSampler");
    CHECK(render::IsTerrainHeightmapResource(heightmap) &&
          render::IsMeshPassExternalResource(heightmap));
    CHECK(render::IsTerrainHeightmapResource(sampler) &&
          render::IsMeshPassExternalResource(sampler));

    const ShaderBindingResource shared =
        TerrainGpuResource(ShaderResourceKind::Sampler, 1, material::SharedWrapSamplerName.Data());
    CHECK(!render::IsTerrainHeightmapResource(shared) &&
          render::IsMeshPassExternalResource(shared));

    const ShaderBindingResource scene =
        TerrainGpuResource(ShaderResourceKind::SampledTexture, 8, "sceneResources_terrainData",
                           shader::ShaderResourceShape::TypedBuffer);
    CHECK(!render::IsTerrainHeightmapResource(scene) && !render::IsMeshPassExternalResource(scene));
    // 앞부분만 같은 이름은 heightmap이 아니다.
    const ShaderBindingResource prefixed =
        TerrainGpuResource(ShaderResourceKind::SampledTexture, 2, "TerrainHeightmapExtra");
    CHECK(!render::IsTerrainHeightmapResource(prefixed));
}

// 단계마다 heightmap 텍스처·샘플러 자리를 찾고, 선언하지 않은 단계는 마커다.
TEST(Renderer_TerrainBindingSlotsPerStage) {
    SystemAllocator allocator;
    ShaderBindingLayout vertex(allocator);
    ShaderBindingLayout pixel(allocator);
    vertex.stage = shader::ShaderStageVertex;
    pixel.stage = shader::ShaderStagePixel;
    REQUIRE(vertex.resources.TryPushBack(
        TerrainGpuResource(ShaderResourceKind::SampledTexture, 3, "TerrainHeightmap")));
    REQUIRE(vertex.resources.TryPushBack(
        TerrainGpuResource(ShaderResourceKind::Sampler, 2, "TerrainHeightmapSampler")));

    render::TerrainBindingSlots slots = render::FindTerrainBindingSlots(vertex, pixel);
    CHECK(slots.textures[0] == 3 && slots.samplers[0] == 2);
    CHECK(slots.textures[1] == render::NoTerrainBindingSlot &&
          slots.samplers[1] == render::NoTerrainBindingSlot);

    // 화소 단계가 텍스처만 선언하면 샘플러는 마커다.
    REQUIRE(pixel.resources.TryPushBack(
        TerrainGpuResource(ShaderResourceKind::SampledTexture, 5, "TerrainHeightmap")));
    slots = render::FindTerrainBindingSlots(vertex, pixel);
    CHECK(slots.textures[1] == 5 && slots.samplers[1] == render::NoTerrainBindingSlot);

    const ShaderBindingLayout empty(allocator);
    const render::TerrainBindingSlots none = render::FindTerrainBindingSlots(empty, empty);
    for (uint32 stage = 0; stage < render::TerrainBindingStageCount; ++stage) {
        CHECK(none.textures[stage] == render::NoTerrainBindingSlot &&
              none.samplers[stage] == render::NoTerrainBindingSlot);
    }
}

// 지형 정점 배치는 location 0 UByte4·stride 4·stream 하나이고, 메시 pass 이름 테이블 slot 8은 지형
// 자료다.
TEST(Renderer_TerrainVertexLayoutAndBindingName) {
    render::MaterialVertexLayout layout;
    layout.attributeCount = 3;
    render::BuildTerrainVertexLayout(layout);
    CHECK(layout.attributeCount == 1 && layout.streamCount == 1);
    CHECK(layout.attributes[0].location == render::RenderMeshPositionLocation &&
          layout.attributes[0].format == graphics::VertexFormat::UByte4 &&
          layout.attributes[0].stream == 0 && layout.attributes[0].offset == 0);
    CHECK(layout.streams[0].stride == render::TerrainVertexStride &&
          layout.streams[0].stepRate == graphics::VertexStepRate::Vertex && layout.sources[0] == 0);

    static_assert(render::TerrainDataSlot < graphics::MaxDrawBufferViews,
                  "terrain data slot fits the draw buffer view limit");
    const graphics::PipelineBindingNames names = render::MeshPassBindingNames();
    CHECK(names.bufferViews[render::TerrainDataSlot] == StringView("sceneResources_terrainData"));
    CHECK(names.bufferViews[render::ClothVerticesSlot] !=
          names.bufferViews[render::TerrainDataSlot]);
}

// 같은 키는 같은 항목·장치 버퍼를 다시 쓰고, 다른 키는 새로 만든다. 정점·index 버퍼 크기와 LOD
// 범위는 CPU 공유 기하와 같고 handle은 Ready다. Release는 모든 handle을 넘긴다.
TEST(Renderer_TerrainGeometryCacheReuseAndRelease) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> retired(allocator);
    TerrainGeometryCache cache(allocator);

    auto first = cache.Find(device, handles, 63, 2, retired);
    REQUIRE(first.IsOk());
    CHECK(MatchesSharedGeometry(*first.Value(), 63, 2));
    CHECK(first.Value()->indexFormat == graphics::IndexFormat::UInt16 &&
          first.Value()->lodCount == 6);
    CHECK(handles.State(first.Value()->vertices).Value() == render::RenderResourceState::Ready &&
          handles.State(first.Value()->indices).Value() == render::RenderResourceState::Ready);
    CHECK(handles.Buffer(first.Value()->vertices).IsOk() &&
          handles.Buffer(first.Value()->indices).IsOk());

    uint64 bytes[4] = {};
    REQUIRE(CreatedBufferBytes(device, bytes, 4) == 2);
    // 정점 64 × 64 × 4개 × 4 byte, index는 LOD 0–5 index 수 합 × 2 byte다.
    const TerrainGeometryGpu& made = *first.Value();
    const uint32 lastLod = made.lodCount - 1;
    CHECK(bytes[0] == 64ull * 64ull * 4ull * render::TerrainVertexStride);
    CHECK(bytes[1] == (uint64{made.lods[lastLod].first} + made.lods[lastLod].count) * 2ull);
    const render::RenderHandle firstVertices = made.vertices;
    const render::RenderHandle firstIndices = made.indices;

    auto again = cache.Find(device, handles, 63, 2, retired);
    REQUIRE(again.IsOk());
    CHECK(again.Value()->vertices == firstVertices && again.Value()->indices == firstIndices);
    CHECK(CreatedBufferBytes(device, bytes, 4) == 2 && cache.Size() == 1);

    // 다른 키(127 × 2 — 정점 65536개)는 32 bit index로 새로 만든다.
    auto wide = cache.Find(device, handles, 127, 2, retired);
    REQUIRE(wide.IsOk());
    CHECK(MatchesSharedGeometry(*wide.Value(), 127, 2));
    CHECK(wide.Value()->indexFormat == graphics::IndexFormat::UInt32 &&
          wide.Value()->lodCount == 7);
    REQUIRE(CreatedBufferBytes(device, bytes, 4) == 4);
    const TerrainGeometryGpu& wideEntry = *wide.Value();
    CHECK(bytes[2] == 65536ull * render::TerrainVertexStride);
    CHECK(bytes[3] == (uint64{wideEntry.lods[6].first} + wideEntry.lods[6].count) * 4ull);
    CHECK(cache.Size() == 2 && handles.Count() == 4 && retired.IsEmpty());

    cache.Release(retired);
    CHECK(cache.Size() == 0 && retired.Size() == 4);
    CHECK(retired[0] == firstVertices && retired[1] == firstIndices);
}

// UE 크기가 아닌 키는 InvalidArgument이고 항목·장치 버퍼·handle을 남기지 않는다(다음 Find도 같은
// 오류).
TEST(Renderer_TerrainGeometryCacheRejectsSizeWithoutEntry) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> retired(allocator);
    TerrainGeometryCache cache(allocator);
    TerrainGpuLogs logs;
    LogInstallScope installed(logs.logs);

    CHECK(cache.Find(device, handles, 64, 1, retired).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Find(device, handles, 63, 3, retired).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Find(device, handles, 64, 1, retired).Error() == ErrorCode::InvalidArgument);
    uint64 bytes[1] = {};
    CHECK(CreatedBufferBytes(device, bytes, 1) == 0);
    CHECK(cache.Size() == 0 && handles.Count() == 0 && retired.IsEmpty());
    CHECK(logs.Count(LogLevel::Error, GeometryFailureTemplate) == 0);
}

// 장치 버퍼 만들기가 실패하면 Error 한 번과 실패 항목을 남기고(handle은 지운다), 같은 키는 다시
// 만들지 않고 DependencyFailed다. 다른 키는 장치가 회복되면 만든다.
TEST(Renderer_TerrainGeometryCacheFailureOnce) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> retired(allocator);
    TerrainGeometryCache cache(allocator);
    TerrainGpuLogs logs;
    LogInstallScope installed(logs.logs);

    device.SetCreateBufferError(ErrorCode::OutOfMemory);
    CHECK(cache.Find(device, handles, 31, 1, retired).Error() == ErrorCode::OutOfMemory);
    CHECK(cache.Size() == 1 && handles.Count() == 0 && retired.IsEmpty());
    CHECK(logs.Count(LogLevel::Error, GeometryFailureTemplate) == 1);

    device.SetCreateBufferError(ErrorCode::None);
    CHECK(cache.Find(device, handles, 31, 1, retired).Error() == ErrorCode::DependencyFailed);
    CHECK(logs.Count(LogLevel::Error, GeometryFailureTemplate) == 1);
    uint64 bytes[2] = {};
    CHECK(CreatedBufferBytes(device, bytes, 2) == 0);

    auto other = cache.Find(device, handles, 31, 2, retired);
    REQUIRE(other.IsOk());
    CHECK(MatchesSharedGeometry(*other.Value(), 31, 2));
    CHECK(cache.Size() == 2 && handles.Count() == 2);

    // 실패 항목은 handle이 없어 Release가 넘기는 것은 성공 항목의 둘뿐이다.
    cache.Release(retired);
    CHECK(retired.Size() == 2 && cache.Size() == 0);
}

// TNR1b3b2(45.2.10절): 지형 그리기 뒤 풀기는 단계마다 heightmap 텍스처 자리를 비우고 샘플러 자리를
// 지운다(다음 머티리얼 그리기의 같은 자리 자기 샘플러가 지형 point·clamp를 이어받지 않게). 없는
// 자리(마커)는 건드리지 않는다.
TEST(Renderer_TerrainHeightmapUnbindClearsSlots) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    graphics::PassDesc pass;
    auto recording = device.BeginPass(pass);
    REQUIRE(recording);
    graphics::CommandContext& commands = *recording.Value();
    const auto vertex = graphics::ShaderStage::Vertex;
    const auto pixel = graphics::ShaderStage::Pixel;
    constexpr uint32 VertexTexture = 2;
    constexpr uint32 PixelTexture = 5;
    constexpr uint32 PixelSampler = 3;
    graphics::SamplerDesc point;
    point.filter = graphics::Filter::Point;
    REQUIRE(commands.SetSampler(pixel, PixelSampler, &point));
    CHECK(device.SamplerDescAt(pixel, PixelSampler).filter == graphics::Filter::Point);

    render::TerrainBindingSlots slots;
    slots.textures[0] = VertexTexture;
    slots.textures[1] = PixelTexture;
    slots.samplers[1] = PixelSampler;
    const usize before = device.Calls().Size();
    render::UnbindTerrainHeightmap(commands, slots, false);
    using Op = RecordingDevice::Op;
    uint32 clears = 0;
    uint32 samplers = 0;
    bool clearedVertex = false;
    bool clearedPixel = false;
    bool sampler = false;
    for (usize index = before; index < device.Calls().Size(); ++index) {
        const RecordingDevice::Call& call = device.Calls()[index];
        clears += call.op == Op::ClearTexture ? 1u : 0u;
        samplers += call.op == Op::SetSampler ? 1u : 0u;
        clearedVertex = clearedVertex ||
                        (call.op == Op::ClearTexture &&
                         call.value == RecordingDevice::ResourceValue(vertex, VertexTexture, 0));
        clearedPixel =
            clearedPixel || (call.op == Op::ClearTexture &&
                             call.value == RecordingDevice::ResourceValue(pixel, PixelTexture, 0));
        sampler = sampler || (call.op == Op::SetSampler &&
                              call.value == RecordingDevice::ResourceValue(pixel, PixelSampler, 0));
    }

    CHECK(clears == 2 && clearedVertex && clearedPixel);
    CHECK(samplers == 1 && sampler);
    CHECK(device.SamplerDescAt(pixel, PixelSampler).filter == graphics::SamplerDesc{}.filter);

    // compute pass(광선 추적 장면의 정점 쓰기)는 자리 0을 compute 단계에서 푼다.
    slots = render::TerrainBindingSlots{};
    slots.textures[0] = VertexTexture;
    const usize first = device.Calls().Size();
    render::UnbindTerrainHeightmap(commands, slots, true);
    REQUIRE(device.Calls().Size() == first + 1);
    CHECK(device.Calls()[first].op == Op::ClearTexture);
    CHECK(device.Calls()[first].value ==
          RecordingDevice::ResourceValue(graphics::ShaderStage::Compute, VertexTexture, 0));
}

// TNR1b3b2(45.2.10절): 기록 실패는 행·단계마다 이어지는 동안 한 번만 알리고, 한 프레임 쉬면 다시
// 알린다.
TEST(Renderer_TerrainRecordFailureReportsOncePerRun) {
    using render::TerrainRecordStep;
    render::TerrainRecordFailure failure;
    // 첫 프레임: 단계마다 한 번, 같은 프레임의 다른 pass는 다시 알리지 않는다.
    CHECK(failure.Note(TerrainRecordStep::Pipeline, 1));
    CHECK(!failure.Note(TerrainRecordStep::Pipeline, 1));
    CHECK(failure.Note(TerrainRecordStep::Material, 1));
    // 이어지는 실패는 알리지 않는다(순서가 바뀌어도).
    CHECK(!failure.Note(TerrainRecordStep::Material, 2));
    CHECK(!failure.Note(TerrainRecordStep::Pipeline, 2));
    // 3프레임은 Pipeline만 실패한다: 4프레임의 Material은 새 실패다.
    CHECK(!failure.Note(TerrainRecordStep::Pipeline, 3));
    CHECK(failure.Note(TerrainRecordStep::Material, 4));
    CHECK(!failure.Note(TerrainRecordStep::Pipeline, 4));
    // 5프레임은 실패가 없다: 6프레임은 모두 새 실패다.
    CHECK(failure.Note(TerrainRecordStep::Pipeline, 6));
    CHECK(failure.Note(TerrainRecordStep::Material, 6));
}

// 간접 인자 template이다(27.7절). 메시는 항목마다 인스턴스 하나이고, 입자와 지형은 항목 하나가
// 그리기 전부를 대신한다. 섹션마다 한 줄이다.
TEST(RendererMeshDraw_IndirectArgsTemplates) {
    const render::RenderMeshSection sections[2] = {{6, 30}, {36, 12}};
    render::DrawBatch draws[2];
    draws[0].sections = sections;
    draws[0].sectionCount = 2;
    draws[0].instanceOffset = 5;
    draws[0].instanceCount = 7;
    draws[1].sections = &sections[1];
    draws[1].sectionCount = 1;
    draws[1].instanceOffset = 1000;
    draws[1].instanceCount = 400;
    draws[1].listEntry = 12;
    uint32 out[3 * render::IndirectArgsTemplateUints] = {};
    render::FillIndirectArgsTemplates(draws, out);
    const uint32 expected[] = {30, 6, 5, 7, 1, 12, 36, 5, 7, 1, 12, 36, 12, 1, 400};
    static_assert(sizeof(expected) == sizeof(out));
    for (usize index = 0; index < 3 * render::IndirectArgsTemplateUints; ++index) {
        CHECK(out[index] == expected[index]);
    }
}

} // namespace terrain_gpu_tests_file
