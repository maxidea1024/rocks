#include "RecordingDevice.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/ParameterBatch.h>
#include <RenderBase/ShaderResourceMap.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderParameterTestFixtures/ShaderResourceFixtures.shaderparams.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

// 생성 파라미터 구조체 테이블의 자원 지도와 묶음 시험이다(Docs/Design/ShaderSystem 16.2절
// SSD64·SSD66 1): 바인딩 layout v5의 (구조체 identity, 멤버 오프셋)으로 찾기(이름이 달라도 맞음),
// 짝 샘플러·공유 샘플러·쓰지 않는 멤버(자리 없음)·멤버가 아닌 쓰기 자원(지도 밖), 음성(생성 테이블
// 아님·멤버 아닌 자원· 다른 구조체·같은 오프셋의 다른 종류·이름 테이블 밖 버퍼 view),
// ParameterBatch::SetParameters의 장치 멤버 값·짝 샘플러 override·그래프 멤버 건너뜀과 Apply가 낸
// 장치 호출.
using namespace rocks;
using namespace rocks::render;
using namespace rocks::shader;
using rocks::render::testing::RecordingDevice;
using rocks::shader_test_fixtures::FixtureMaterial;

namespace shader_resource_parameter_tests_file {

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

constexpr const ShaderParameterLayout& MaterialLayout = ShaderParameterLayoutOf<FixtureMaterial>();

const ShaderParameterResource& Member(StringView name) noexcept {
    for (const ShaderParameterResource& resource : MaterialLayout.resources) {
        if (resource.name == name) {
            return resource;
        }
    }

    return MaterialLayout.resources[0];
}

// 멤버의 바인딩 자원(워커가 낸 v5 항목과 같은 모양)이다. name은 셰이더 철자이고 지도는 보지 않는다.
ShaderBindingResource Bound(ShaderResourceKind kind, uint16 slot, const char* name,
                            const ShaderParameterResource& member) noexcept {
    ShaderBindingResource resource;
    resource.kind = kind;
    resource.slot = slot;
    resource.name = StringView(name);
    if (kind != ShaderResourceKind::Sampler) {
        resource.shape = member.shape;
        resource.component = member.component;
        resource.structureStride = member.structureStride;
    }

    resource.structId = MaterialLayout.structId;
    resource.memberOffset = member.offset;
    return resource;
}

// scene_depth의 slot이다. Vulkan binding은 종류를 이어 매겨 텍스처 slot이 이름 테이블 상한과 같거나
// 클 수 있다(이름 테이블 slot은 버퍼 view·쓰기 자원만이다).
constexpr uint16 DepthSlot = static_cast<uint16>(graphics::MaxPipelineNamedSlots);

// PS: cbuffer(지도 밖), albedo(셰이더 철자를 일부러 다르게)·짝, codes, lights(typed), scene_depth와
// 짝, SharedWrapSampler(공유), RocksDebugBuffer(멤버 아닌 쓰기 자원 — 지도 밖). shadow·coverage·
// scene_color는 셰이더가 쓰지 않는다.
struct Stages {
    Stages() noexcept : pixel(Allocator_()) {
        pixel.stage = ShaderStagePixel;
        ShaderBindingResource constants;
        constants.kind = ShaderResourceKind::ConstantBuffer;
        constants.name = "FixtureMaterial";
        constants.constantBufferBytes = MaterialLayout.totalBytes;
        (void)pixel.resources.TryPushBack(constants);
        (void)pixel.resources.TryPushBack(
            Bound(ShaderResourceKind::SampledTexture, 0, "albedoRenamed", Member("albedo")));
        (void)pixel.resources.TryPushBack(
            Bound(ShaderResourceKind::SampledTexture, 1, "codes", Member("codes")));
        (void)pixel.resources.TryPushBack(
            Bound(ShaderResourceKind::SampledTexture, 2, "lights", Member("lights")));
        (void)pixel.resources.TryPushBack(Bound(ShaderResourceKind::SampledTexture, DepthSlot,
                                                "scene_depth", Member("scene_depth")));
        ShaderBindingResource debug;
        debug.kind = ShaderResourceKind::StorageBufferReadWrite;
        debug.slot = 0;
        debug.name = "RocksDebugBuffer";
        debug.shape = ShaderResourceShape::RawBuffer;
        (void)pixel.resources.TryPushBack(debug);
        (void)pixel.resources.TryPushBack(
            Bound(ShaderResourceKind::Sampler, 0, "albedoSampler", Member("albedo")));
        (void)pixel.resources.TryPushBack(
            Bound(ShaderResourceKind::Sampler, 1, "scene_depthSampler", Member("scene_depth")));
        ShaderBindingResource shared;
        shared.kind = ShaderResourceKind::Sampler;
        shared.slot = 2;
        shared.name = "SharedWrapSampler";
        shared.sharedSampler = true;
        (void)pixel.resources.TryPushBack(shared);
        names.bufferViews[0] = "lights";
    }

    ShaderBindingResource& Find(StringView name) noexcept {
        for (ShaderBindingResource& resource : pixel.resources) {
            if (resource.name == name) {
                return resource;
            }
        }

        return pixel.resources[0];
    }

    ShaderBindingLayout pixel;
    graphics::PipelineBindingNames names;
};

usize EntryOf(const ShaderResourceMap& map, StringView name) noexcept {
    auto found = map.Find(name);
    return found ? found.Value() : map.Table().Size();
}

usize CountOps(const RecordingDevice& device, RecordingDevice::Op op) noexcept {
    usize count = 0;
    for (const RecordingDevice::Call& call : device.Calls()) {
        count += call.op == op ? 1u : 0u;
    }

    return count;
}

bool Recorded(const RecordingDevice& device, RecordingDevice::Op op, uint64 value) noexcept {
    for (const RecordingDevice::Call& call : device.Calls()) {
        if (call.op == op && call.value == value) {
            return true;
        }
    }

    return false;
}

// external(23.5절 개정 33): 구조체 멤버가 아닌 텍스처·샘플러는 external이 참이면 지도
// 밖이고(호출자가 묶는다), external이 없거나 거짓이면 지금처럼 거부한다.
bool ExternalMaterialTexture(const ShaderBindingResource& resource) noexcept {
    return resource.name == StringView("MaterialTexture0") ||
           resource.name == StringView("MaterialTexture0Sampler");
}

TEST(RenderBase_ShaderResourceMapLeavesExternalResources) {
    Stages stages;
    ShaderBindingResource texture;
    texture.kind = ShaderResourceKind::SampledTexture;
    texture.slot = 5;
    texture.name = "MaterialTexture0";
    texture.shape = ShaderResourceShape::Texture2D;
    texture.component = ShaderComponentType::Float;
    ShaderBindingResource sampler;
    sampler.kind = ShaderResourceKind::Sampler;
    sampler.slot = 5;
    sampler.name = "MaterialTexture0Sampler";
    REQUIRE(stages.pixel.resources.TryPushBack(texture));
    REQUIRE(stages.pixel.resources.TryPushBack(sampler));
    const ShaderBindingLayout* layouts[] = {nullptr, &stages.pixel};
    const char* reason = nullptr;
    CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, layouts, stages.names, &reason) &&
          reason != nullptr);
    auto map = ShaderResourceMap::Build(Allocator_(), MaterialLayout, layouts, stages.names,
                                        &reason, &ExternalMaterialTexture);
    REQUIRE(map);
    CHECK(map.Value().Table().Size() == 12);
    CHECK(!map.Value().Find("MaterialTexture0") && !map.Value().Find("MaterialTexture0Sampler"));
    // external이 거짓인 멤버 밖 자원은 그대로 거부한다.
    stages.Find("MaterialTexture0Sampler").name = "OtherSampler";
    CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, layouts, stages.names, &reason,
                                    &ExternalMaterialTexture));
}

TEST(RenderBase_ShaderResourceMapFromGeneratedTable) {
    Stages stages;
    const ShaderBindingLayout* layouts[] = {nullptr, &stages.pixel};
    const char* reason = "";
    auto map =
        ShaderResourceMap::Build(Allocator_(), MaterialLayout, layouts, stages.names, &reason);
    if (!map) {
        fprintf(stderr, "%s\n", reason);
    }

    REQUIRE(map);
    const ShaderResourceMap& value = map.Value();
    // 지도는 layout을 복사해 갖는다.
    REQUIRE(value.Layout() != nullptr);
    CHECK(value.Layout() != &MaterialLayout);
    CHECK(value.Layout()->structId == MaterialLayout.structId);
    CHECK(value.Layout()->resources.Size() == MaterialLayout.resources.Size());
    // 자원 7 + 짝 샘플러 4 + 공유 샘플러 1.
    REQUIRE(value.Table().Size() == 12);
    const usize albedo = EntryOf(value, "albedo");
    const usize pair = EntryOf(value, "albedoSampler");
    REQUIRE(albedo < value.Table().Size() && pair < value.Table().Size());
    CHECK(value.Table()[albedo].kind == ResourceParameterKind::Texture &&
          value.Table()[albedo].memberKind == ShaderParameterResourceKind::DeviceTexture &&
          value.Table()[albedo].memberOffset == Member("albedo").offset);
    CHECK(value.Table()[pair].kind == ResourceParameterKind::Sampler &&
          value.Table()[pair].memberOffset == Member("albedo").offset);
    // 셰이더 철자가 달라도(albedoRenamed) identity·멤버 오프셋으로 찾는다.
    REQUIRE(value.PlacementsOf(albedo).Size() == 1);
    CHECK(value.PlacementsOf(albedo)[0].stage == graphics::ShaderStage::Pixel &&
          value.PlacementsOf(albedo)[0].slot == 0);
    CHECK(value.PlacementsOf(pair)[0].slot == 0);
    CHECK(value.PlacementsOf(EntryOf(value, "codes"))[0].component == ShaderComponentType::Uint);
    // 버퍼 view는 이름 테이블 slot이다.
    const usize lights = EntryOf(value, "lights");
    CHECK(value.Table()[lights].kind == ResourceParameterKind::BufferView &&
          value.PlacementsOf(lights)[0].slot == 0);
    // 그래프 멤버(포함 구조체에서 펼친 이름)와 짝.
    const usize depth = EntryOf(value, "scene_depth");
    CHECK(value.Table()[depth].memberKind == ShaderParameterResourceKind::GraphTexture &&
          value.PlacementsOf(depth).Size() == 1 && value.PlacementsOf(depth)[0].slot == DepthSlot &&
          value.PlacementsOf(EntryOf(value, "scene_depthSampler"))[0].slot == 1);
    // 셰이더가 쓰지 않는 멤버는 자리 없는 항목이다(오류 아님).
    CHECK(value.PlacementsOf(EntryOf(value, "shadow")).IsEmpty() &&
          value.PlacementsOf(EntryOf(value, "shadowSampler")).IsEmpty() &&
          value.PlacementsOf(EntryOf(value, "coverage")).IsEmpty() &&
          value.PlacementsOf(EntryOf(value, "scene_color")).IsEmpty());
    // 공유 샘플러는 멤버 없는 항목이다.
    const usize shared = EntryOf(value, "SharedWrapSampler");
    REQUIRE(shared < value.Table().Size());
    CHECK(!value.Table()[shared].HasMember() && value.PlacementsOf(shared)[0].sharedSampler &&
          value.PlacementsOf(shared)[0].slot == 2);
    CHECK(EntryOf(value, "RocksDebugBuffer") == value.Table().Size());
    // 그리기마다 도는 목록은 멤버이면서 자리가 있는 항목 모두이고 표 순서다.
    usize bound = 0;
    for (usize index = 0; index < value.Table().Size(); ++index) {
        if (!value.Table()[index].HasMember() || value.PlacementsOf(index).IsEmpty()) {
            continue;
        }

        REQUIRE(bound < value.BoundMembers().Size());
        CHECK(value.BoundMembers()[bound] == index);
        ++bound;
    }

    CHECK(bound == value.BoundMembers().Size());
    CHECK((bound != 0 && bound < value.Table().Size()));
    CHECK(StringView(ResourceParameterKindName(ResourceParameterKind::WritableBuffer)) ==
          "WritableBuffer");

    // 손으로 쓴 테이블(identity 없음)는 생성 테이블 경로가 아니다.
    const ShaderParameterLayout handWritten(MaterialLayout.name, false, MaterialLayout.totalBytes,
                                            MaterialLayout.members);
    CHECK(ShaderResourceMap::Build(Allocator_(), handWritten, layouts, stages.names, &reason)
              .Error() == ErrorCode::InvalidArgument);
    // 멤버가 아닌 텍스처, 다른 구조체의 멤버.
    {
        Stages other;
        other.Find("codes").structId = 0;
        other.Find("codes").memberOffset = NoShaderParameterMember;
        const ShaderBindingLayout* list[] = {&other.pixel};
        CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, list, other.names, &reason));
        CHECK(strstr(reason, "not a member") != nullptr);
        other.Find("codes").structId = MaterialLayout.structId + 1;
        other.Find("codes").memberOffset = Member("codes").offset;
        CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, list, other.names, &reason));
        CHECK(strstr(reason, "not a member") != nullptr);
    }

    // 같은 멤버 오프셋의 다른 종류(텍스처 멤버 자리에 구조화 버퍼).
    {
        Stages other;
        ShaderBindingResource& codes = other.Find("codes");
        codes.kind = ShaderResourceKind::StorageBufferRead;
        codes.shape = ShaderResourceShape::StructuredBuffer;
        codes.component = ShaderComponentType::None;
        codes.structureStride = 16;
        codes.slot = 9;
        const ShaderBindingLayout* list[] = {&other.pixel};
        CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, list, other.names, &reason));
        CHECK(strstr(reason, "differ in kind") != nullptr);
    }

    // 이름 테이블 마지막 slot(15 — Renderer 45.2.10절 TNR1b3b0)도 그 slot으로 둔다.
    {
        Stages other;
        other.names.bufferViews[0] = StringView();
        other.names.bufferViews[graphics::MaxPipelineNamedSlots - 1] = "lights";
        const ShaderBindingLayout* list[] = {&other.pixel};
        auto high = ShaderResourceMap::Build(Allocator_(), MaterialLayout, list, other.names);
        REQUIRE(high);
        CHECK(high.Value().PlacementsOf(EntryOf(high.Value(), "lights"))[0].slot ==
              graphics::MaxPipelineNamedSlots - 1);
    }

    // 버퍼 view가 이름 테이블에 없음.
    {
        Stages other;
        other.names.bufferViews[0] = StringView();
        const ShaderBindingLayout* list[] = {&other.pixel};
        CHECK(!ShaderResourceMap::Build(Allocator_(), MaterialLayout, list, other.names, &reason));
        CHECK(strstr(reason, "binding names") != nullptr);
    }
}

TEST(RenderBase_ParameterBatchSetsGeneratedParameters) {
    RecordingDevice device(Allocator_());
    Stages stages;
    const ShaderBindingLayout* layouts[] = {&stages.pixel};
    auto map = ShaderResourceMap::Build(Allocator_(), MaterialLayout, layouts, stages.names);
    REQUIRE(map);
    graphics::TextureDesc albedoDesc;
    albedoDesc.width = 4;
    albedoDesc.height = 4;
    albedoDesc.format = graphics::PixelFormat::RGBA8Unorm;
    graphics::TextureDesc codesDesc = albedoDesc;
    codesDesc.format = graphics::PixelFormat::R8Uint;
    // codes 멤버는 Texture2DArray<uint4>다.
    codesDesc.dimension = graphics::TextureDimension::Texture2DArray;
    codesDesc.arraySize = 2;
    const graphics::TextureHandle albedo = device.CreateTexture(albedoDesc, {}).Value();
    const graphics::TextureHandle codes = device.CreateTexture(codesDesc, {}).Value();
    const uint8 bufferBytes[64] = {};
    graphics::BufferDesc bufferDesc;
    bufferDesc.size = sizeof(bufferBytes);
    bufferDesc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer =
        device.CreateBuffer(bufferDesc, Span<const uint8>(bufferBytes, sizeof(bufferBytes)));
    REQUIRE(buffer);
    graphics::BufferViewDesc viewDesc;
    viewDesc.kind = graphics::BufferViewKind::Typed;
    viewDesc.format = graphics::PixelFormat::RGBA32Float;
    auto lightsView = device.CreateBufferView(buffer.Value(), viewDesc);
    REQUIRE(lightsView);
    const graphics::BufferViewHandle lights = lightsView.Value();

    ParameterBatch batch(Allocator_(), map.Value());
    FixtureMaterial values;
    // Initialize 전.
    CHECK(batch.SetParameters(values).Error() == ErrorCode::InvalidArgument);
    REQUIRE(batch.Initialize());
    values.albedo.texture = albedo;
    values.codes.texture = codes;
    values.lights.view = lights;
    graphics::SamplerDesc point;
    point.filter = graphics::Filter::Point;
    values.albedo.sampler = SamplerOverride::Of(point);
    // 그래프 멤버(scene_depth)는 null 그대로다 — 묶음의 값이 아니다.
    REQUIRE(batch.SetParameters(values));
    graphics::SamplerDesc wrap;
    REQUIRE(batch.SetSampler("SharedWrapSampler", wrap));
    const char* reason = "";
    if (!batch.Validate(device, &reason)) {
        fprintf(stderr, "%s\n", reason);
        REQUIRE(false);
    }

    graphics::PassDesc pass;
    auto recording = device.BeginPass(pass);
    REQUIRE(recording);
    graphics::CommandContext& commands = *recording.Value();
    REQUIRE(batch.Apply(commands, &reason));
    using Op = RecordingDevice::Op;
    const auto pixel = graphics::ShaderStage::Pixel;
    // 장치 텍스처 둘만 묶는다(그래프 멤버 scene_depth와 그 짝, 쓰지 않는 멤버는 건너뛴다). 짝
    // 샘플러는 override(Point), 공유 샘플러는 준 값(Trilinear)이다.
    CHECK(CountOps(device, Op::SetTexture) == 2);
    CHECK(Recorded(device, Op::SetTexture, RecordingDevice::ResourceValue(pixel, 0, 1)));
    CHECK(Recorded(device, Op::SetTexture, RecordingDevice::ResourceValue(pixel, 1, 1)));
    CHECK(CountOps(device, Op::SetSampler) == 2);
    CHECK(Recorded(device, Op::SetSampler,
                   RecordingDevice::ResourceValue(
                       pixel, 0, 1u + static_cast<uint32>(graphics::Filter::Point))));
    CHECK(Recorded(device, Op::SetSampler,
                   RecordingDevice::ResourceValue(
                       pixel, 2, 1u + static_cast<uint32>(graphics::Filter::Trilinear))));
    CHECK(CountOps(device, Op::SetBufferView) == 1);
    CHECK(Recorded(device, Op::SetBufferView, (0u << 1) | 1u));
    CHECK(device.NullTextureBindings() == 0);

    // override를 지우면 짝 샘플러 값도 지워진다(텍스처 desc로 되돌림). 다시 검증해야 묶는다.
    values.albedo.sampler = SamplerOverride{};
    REQUIRE(batch.SetParameters(values));
    CHECK(!batch.IsValidated());
    REQUIRE(batch.Validate(device));
    REQUIRE(batch.Apply(commands));
    CHECK(Recorded(device, Op::SetSampler, RecordingDevice::ResourceValue(pixel, 0, 0)));
    REQUIRE(device.EndFrame());

    // 장치 멤버 null은 Validate가 막는다.
    values.codes.texture = graphics::TextureHandle{};
    REQUIRE(batch.SetParameters(values));
    CHECK(!batch.Validate(device));
    // 잘못된 샘플러 desc, 다른 layout, null 값.
    values.codes.texture = codes;
    values.albedo.sampler = SamplerOverride::Of(point);
    values.albedo.sampler.desc.maxAnisotropy = graphics::MaxMaxAnisotropy + 1;
    CHECK(batch.SetParameters(values).Error() == ErrorCode::InvalidArgument);
    const shader::ShaderParameterLayout& other =
        ShaderParameterLayoutOf<shader_test_fixtures::FixtureComposite>();
    CHECK(batch.SetParameters(&values, other).Error() == ErrorCode::InvalidArgument);
    CHECK(batch.SetParameters(nullptr, MaterialLayout).Error() == ErrorCode::InvalidArgument);

    // 손으로 쓴 테이블 지도의 묶음은 구조체를 받지 않는다.
    constexpr ResourceParameter table[] = {{"codes", ResourceParameterKind::Texture}};
    ShaderBindingLayout plain(Allocator_());
    plain.stage = ShaderStagePixel;
    ShaderBindingResource texture;
    texture.kind = ShaderResourceKind::SampledTexture;
    texture.name = "codes";
    texture.shape = ShaderResourceShape::Texture2D;
    texture.component = ShaderComponentType::Uint;
    (void)plain.resources.TryPushBack(texture);
    const ShaderBindingLayout* plainList[] = {&plain};
    auto plainMap = ShaderResourceMap::Build(Allocator_(), table, plainList, stages.names);
    REQUIRE(plainMap);
    CHECK(plainMap.Value().Layout() == nullptr);
    ParameterBatch plainBatch(Allocator_(), plainMap.Value());
    REQUIRE(plainBatch.Initialize());
    values.albedo.sampler = SamplerOverride{};
    CHECK(plainBatch.SetParameters(values).Error() == ErrorCode::InvalidArgument);
}

// 가속 구조 자리는 가속 구조 view만 받는다(Docs/Design/RayScene 3장).
TEST(RenderBase_ParameterBatchChecksAccelerationStructureViews) {
    RecordingDevice device(Allocator_());
    constexpr ResourceParameter table[] = {{"rayScene", ResourceParameterKind::BufferView}};
    ShaderBindingLayout layout(Allocator_());
    layout.stage = ShaderStagePixel;
    ShaderBindingResource scene;
    scene.kind = ShaderResourceKind::StorageBufferRead;
    scene.name = "rayScene";
    scene.shape = ShaderResourceShape::AccelerationStructure;
    REQUIRE(layout.resources.TryPushBack(scene));
    const ShaderBindingLayout* layouts[] = {&layout};
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "rayScene";
    auto map = ShaderResourceMap::Build(Allocator_(), table, layouts, names);
    REQUIRE(map);
    // 가속 구조 저장소는 초기 내용을 받지 않는다(AllowsBufferTransfer).
    graphics::BufferDesc bufferDesc;
    bufferDesc.size = 256;
    bufferDesc.usage = graphics::BufferUsage::AccelerationStructure;
    auto buffer = device.CreateBuffer(bufferDesc, {});
    REQUIRE(buffer);
    graphics::BufferViewDesc viewDesc;
    viewDesc.kind = graphics::BufferViewKind::AccelerationStructure;
    viewDesc.level = graphics::AccelerationStructureLevel::Top;
    auto structure = device.CreateBufferView(buffer.Value(), viewDesc);
    viewDesc.kind = graphics::BufferViewKind::Raw;
    auto raw = device.CreateBufferView(buffer.Value(), viewDesc);
    REQUIRE(structure && raw);
    ParameterBatch batch(Allocator_(), map.Value());
    REQUIRE(batch.Initialize());
    REQUIRE(batch.SetBufferView("rayScene", structure.Value()));
    CHECK(batch.Validate(device));
    REQUIRE(batch.SetBufferView("rayScene", raw.Value()));
    CHECK(!batch.Validate(device));
}

// 텍스처 slot 비우기(RenderBase 9.13절 2항, 개정 79): (단계, slot)으로 기록되고, 범위 밖은
// 무시하며, NullTextureBindings를 세지 않는다(SetTexture(null)은 센다).
TEST(RenderBase_ClearTextureRecordsWithoutNullBinding) {
    RecordingDevice device(Allocator_());
    graphics::TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    auto texture = device.CreateTexture(desc, {});
    REQUIRE(texture);

    graphics::PassDesc pass;
    auto recording = device.BeginPass(pass);
    REQUIRE(recording);
    graphics::CommandContext& commands = *recording.Value();
    using Op = RecordingDevice::Op;
    const auto pixel = graphics::ShaderStage::Pixel;
    const auto vertex = graphics::ShaderStage::Vertex;
    constexpr uint32 Slot = 3;
    commands.SetTexture(pixel, Slot, texture.Value());
    commands.ClearTexture(pixel, Slot);
    commands.ClearTexture(vertex, 0);
    // 범위 밖 slot은 무시한다.
    commands.ClearTexture(pixel, graphics::MaxResourceSlots);
    CHECK(CountOps(device, Op::ClearTexture) == 2);
    CHECK(Recorded(device, Op::ClearTexture, RecordingDevice::ResourceValue(pixel, Slot, 0)));
    CHECK(Recorded(device, Op::ClearTexture, RecordingDevice::ResourceValue(vertex, 0, 0)));
    CHECK(device.NullTextureBindings() == 0);

    // 대조: null 묶기는 대체 묶음이라 센다.
    commands.SetTexture(pixel, Slot, graphics::TextureHandle{});
    CHECK(device.NullTextureBindings() == 1);
    REQUIRE(device.EndFrame());
}

} // namespace shader_resource_parameter_tests_file
