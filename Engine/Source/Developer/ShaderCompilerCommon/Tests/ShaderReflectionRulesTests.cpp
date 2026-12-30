#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCompilerCommon/ShaderReflection.h>
#include <ShaderCompilerCommon/ShaderSpirvBindings.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

// 공용 바인딩 규칙 시험이다(Docs/Design/ShaderSystem 16.1절 SSD30·SSD33, SH2b1 — 도구 없이 리플렉션
// 모델을 손으로 만든다): 정상 셰이더의 값 1(attribute·render target 마스크, 정렬, 짝 출처, 공유
// 샘플러, 루트 상수 분리, 상수 버퍼 멤버), 레이아웃 표 대조 양성·음성, 5항 반례(스칼라
// 배열·float3x3·bool·double· half·암묵 padding·슬롯 타입 섞기·구조체 배열·2단 구조체·padding 없는
// 구조체·$Globals), job 형식 상한 (넓은 형식 통과·좁은 형식 오류 — 텍스처 17장·SV_Target4·PS
// UAV·루트 상수 크기·단계 사이 vec4), 시맨틱 음성, 짝 이름 음성, binding 충돌·자원 배열·루트 상수
// 둘.
using namespace rocks;

namespace shader_reflection_rules_tests_file {

using namespace rocks::shader;

namespace {

SystemAllocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

using B = ShaderReflectedBase;
constexpr uint32 Top = NoShaderReflectedParent;

// 멤버 하나다(parent는 같은 상수 버퍼 안 상대 색인 또는 Top).
ShaderReflectedMember M(const char* name, B base, uint32 columns, uint32 offset,
                        uint32 elements = 0, uint32 parent = Top, uint32 rows = 1,
                        uint32 bytes = 0) noexcept {
    ShaderReflectedMember member;
    member.name = StringView(name);
    member.base = base;
    member.rows = rows;
    member.columns = columns;
    member.elements = elements;
    member.offset = offset;
    member.bytes = bytes;
    member.parent = parent;
    return member;
}

ShaderReflectedMember Matrix(const char* name, uint32 offset, uint32 rows = 4,
                             uint32 columns = 4) noexcept {
    return M(name, B::Float, columns, offset, 0, Top, rows);
}

// 종류의 기본 모양이다(값 1 v3 규칙 — 텍스처는 Texture2D float, 구조화는 raw).
void DefaultShape(ShaderReflectedResource& resource) noexcept {
    switch (resource.kind) {
    case ShaderResourceKind::SampledTexture:
    case ShaderResourceKind::StorageImage:
        resource.shape = ShaderResourceShape::Texture2D;
        resource.component = ShaderComponentType::Float;
        break;
    case ShaderResourceKind::StorageBufferRead:
    case ShaderResourceKind::StorageBufferReadWrite:
        resource.shape = ShaderResourceShape::RawBuffer;
        break;
    default:
        break;
    }
}

struct Case {
    explicit Case(uint32 stage) noexcept : reflection(TestAllocator()) {
        reflection.stage = stage;
    }

    void Resource(ShaderResourceKind kind, const char* name, uint32 slot) noexcept {
        ShaderReflectedResource resource;
        resource.kind = kind;
        resource.name = StringView(name);
        resource.slot = slot;
        DefaultShape(resource);
        REQUIRE(reflection.resources.TryPushBack(resource));
    }

    void Buffer(const char* name, uint32 slot, std::initializer_list<ShaderReflectedMember> members,
                bool root = false) noexcept {
        ShaderReflectedResource resource;
        resource.kind = ShaderResourceKind::ConstantBuffer;
        resource.name = StringView(name);
        resource.slot = slot;
        resource.rootConstants = root;
        resource.firstMember = static_cast<uint32>(reflection.members.Size());
        for (ShaderReflectedMember member : members) {
            member.parent = member.parent == Top ? Top : member.parent + resource.firstMember;
            REQUIRE(reflection.members.TryPushBack(member));
        }

        resource.memberCount = static_cast<uint32>(members.size());
        REQUIRE(reflection.resources.TryPushBack(resource));
    }

    void In(const char* semantic, uint32 index = 0) noexcept {
        REQUIRE(
            reflection.inputs.TryPushBack(ShaderReflectedSignature{StringView(semantic), index}));
    }

    void Out(const char* semantic, uint32 index = 0) noexcept {
        REQUIRE(
            reflection.outputs.TryPushBack(ShaderReflectedSignature{StringView(semantic), index}));
    }

    ShaderReflection reflection;
};

struct Formats {
    Formats() noexcept {
        REQUIRE(LoadShaderFormatDefinition(ShaderFormatDirectory, "D3D12_SM6", d3d12));
        REQUIRE(LoadShaderFormatDefinition(ShaderFormatDirectory, "D3D11_SM5", d3d11));
        REQUIRE(LoadShaderFormatDefinition(ShaderFormatDirectory, "VULKAN_SM5", vulkan));
        REQUIRE(LoadShaderFormatDefinition(ShaderFormatDirectory, "GLES31_PC", gles));
    }

    ShaderFormatDefinition d3d12;
    ShaderFormatDefinition d3d11;
    ShaderFormatDefinition vulkan;
    ShaderFormatDefinition gles;
};

// 규칙 결과다. 실패면 진단에 part가 있어야 참이다(part가 null이면 성공을 기대한다).
bool Expect(const ShaderFormatDefinition& format, const Case& test, const char* part,
            Span<const ShaderParameterLayout> layouts = {}) noexcept {
    ShaderBindingLayout layout(TestAllocator());
    String diagnostics(TestAllocator());
    const bool ok =
        NormalizeShaderReflection(format, test.reflection, layouts, layout, diagnostics);
    const bool expected =
        part == nullptr ? ok : (!ok && strstr(diagnostics.CStr(), part) != nullptr);
    if (!expected) {
        fprintf(stderr, "binding rules on %s (expected %s): %s\n", format.id,
                part == nullptr ? "success" : part, ok ? "success" : diagnostics.CStr());
    }

    return expected;
}

// 상수 버퍼 멤버 하나로 된 PS의 결과다.
bool ExpectBuffer(const ShaderFormatDefinition& format,
                  std::initializer_list<ShaderReflectedMember> members, const char* part) noexcept {
    Case test(ShaderStagePixel);
    test.Out("SV_Target");
    test.Buffer("Probe", 0, members);
    return Expect(format, test, part);
}

// 정상 VS 한 벌이다.
Case SampleVertex() noexcept {
    Case test(ShaderStageVertex);
    test.In("ATTRIBUTE", 0);
    test.In("ATTRIBUTE", 3);
    test.In("SV_VertexID");
    test.Out("SV_Position");
    test.Out("TEXCOORD", 0);
    test.Out("TEXCOORD", 1);
    test.Buffer(
        "View", 0,
        {Matrix("viewProjection", 0), M("tint", B::Float, 4, 64), M("time", B::Float, 1, 80)});
    test.Buffer("Draw", 0, {M("color", B::Float, 4, 0)}, true);
    test.Resource(ShaderResourceKind::SampledTexture, "Albedo", 0);
    test.Resource(ShaderResourceKind::SampledTexture, "Noise", 1);
    test.Resource(ShaderResourceKind::Sampler, "AlbedoSampler", 0);
    test.Resource(ShaderResourceKind::Sampler, "SharedWrapSampler", 1);
    test.Resource(ShaderResourceKind::StorageBufferRead, "Lights", 2);
    return test;
}

constexpr ShaderParameterMember ViewMembers[] = {
    {"viewProjection", ShaderParameterType::Float4x4, 0, 0},
    {"tint", ShaderParameterType::Float4, 64, 0},
    {"time", ShaderParameterType::Float, 80, 0}};

} // namespace

TEST(ShaderBindingRules_NormalizesASampleShader) {
    const Formats formats;
    const Case test = SampleVertex();
    ShaderBindingLayout layout(TestAllocator());
    String diagnostics(TestAllocator());
    REQUIRE(NormalizeShaderReflection(formats.d3d12, test.reflection, {}, layout, diagnostics));
    CHECK(layout.stage == ShaderStageVertex && layout.attributeMask == 0b1001 &&
          layout.renderTargetMask == 0 && layout.rootConstantBytes == 16);
    // 자원은 (종류, slot) 순이고 루트 상수는 자원 표에 없다.
    REQUIRE(layout.resources.Size() == 6);
    CHECK(layout.resources[0].kind == ShaderResourceKind::ConstantBuffer &&
          layout.resources[0].name == StringView("View") &&
          layout.resources[0].constantBufferBytes == 96 && layout.resources[0].memberCount == 3);
    CHECK(layout.resources[1].name == StringView("Albedo") &&
          layout.resources[1].samplerSource == ShaderSamplerSource::Own);
    CHECK(layout.resources[2].name == StringView("Noise") &&
          layout.resources[2].samplerSource == ShaderSamplerSource::None);
    CHECK(layout.resources[3].kind == ShaderResourceKind::StorageBufferRead &&
          layout.resources[3].slot == 2);
    CHECK(layout.resources[4].name == StringView("AlbedoSampler") &&
          !layout.resources[4].sharedSampler);
    CHECK(layout.resources[5].sharedSampler);
    const Span<const ShaderBindingMember> members = layout.MembersOf(layout.resources[0]);
    REQUIRE(members.Size() == 3);
    CHECK(members[0].bytes == 64 && members[1].offset == 64 && members[2].offset == 80 &&
          members[2].bytes == 4);
    // 같은 리플렉션은 모든 형식에서 같은 규칙이다(상한 안).
    CHECK(Expect(formats.vulkan, test, nullptr));
    CHECK(Expect(formats.d3d11, test, nullptr));

    // 레이아웃 표 대조: 맞으면 통과, 오프셋·이름·크기·루트 표시가 다르면 오류.
    const ShaderParameterLayout good[] = {{"View", false, 96, ViewMembers}};
    CHECK(Expect(formats.d3d12, test, nullptr, good));
    const ShaderParameterMember moved[] = {{"viewProjection", ShaderParameterType::Float4x4, 0, 0},
                                           {"tint", ShaderParameterType::Float4, 64, 0},
                                           {"time", ShaderParameterType::Float, 84, 0}};
    const ShaderParameterLayout wrongOffset[] = {{"View", false, 96, moved}};
    CHECK(Expect(formats.d3d12, test, "does not match the shader member", wrongOffset));
    const ShaderParameterLayout wrongSize[] = {{"View", false, 112, ViewMembers}};
    CHECK(Expect(formats.d3d12, test, "total size", wrongSize));
    const ShaderParameterLayout wrongRoot[] = {{"View", true, 96, ViewMembers}};
    CHECK(Expect(formats.d3d12, test, "root constants", wrongRoot));
    const ShaderParameterMember color[] = {{"color", ShaderParameterType::Float4, 0, 0}};
    const ShaderParameterLayout rootTable[] = {{"Draw", true, 16, color}};
    CHECK(Expect(formats.d3d12, test, nullptr, rootTable));
    const ShaderParameterLayout rootAsBuffer[] = {{"Draw", false, 16, color}};
    CHECK(Expect(formats.d3d12, test, "root constants", rootAsBuffer));
}

TEST(ShaderBindingRules_ConstantBufferCounterexamples) {
    const Formats formats;
    const ShaderFormatDefinition& format = formats.d3d12;
    // 양성 대조.
    CHECK(ExpectBuffer(format, {M("a", B::Float, 3, 0), M("b", B::Float, 1, 12)}, nullptr));
    CHECK(ExpectBuffer(format, {M("a", B::Float, 4, 0, 4), Matrix("m", 64)}, nullptr));
    CHECK(ExpectBuffer(format,
                       {M("a", B::Float, 1, 0), M("s", B::Struct, 0, 16, 0, Top, 0, 32),
                        M("x", B::Float, 4, 0, 0, 1), M("y", B::Int, 4, 16, 0, 1)},
                       nullptr));
    // 5항 반례.
    CHECK(ExpectBuffer(format, {M("a", B::Float, 1, 0, 2), M("b", B::Float, 1, 20)},
                       "arrays need 16-byte elements"));
    CHECK(ExpectBuffer(format, {Matrix("m", 0, 3, 3), M("s", B::Float, 1, 44)},
                       "type is not allowed"));
    CHECK(ExpectBuffer(format, {M("flag", B::Bool, 1, 0)}, "type is not allowed"));
    CHECK(ExpectBuffer(format, {M("d", B::Double, 1, 0)}, "type is not allowed"));
    CHECK(ExpectBuffer(format, {M("h", B::Half, 1, 0)}, "type is not allowed"));
    CHECK(ExpectBuffer(format, {M("a", B::Float, 1, 0), M("b", B::Float, 3, 4)},
                       "packing rule gives 16"));
    CHECK(ExpectBuffer(format, {M("a", B::Float, 1, 0), M("b", B::Float, 1, 8)},
                       "packing rule gives 4"));
    CHECK(ExpectBuffer(format, {M("a", B::Float, 1, 0), M("b", B::Int, 1, 4)}, "must not mix"));
    CHECK(ExpectBuffer(format,
                       {M("s", B::Struct, 0, 0, 2, Top, 0, 32), M("x", B::Float, 4, 0, 0, 0)},
                       "arrays of structs"));
    CHECK(ExpectBuffer(format,
                       {M("s", B::Struct, 0, 0, 0, Top, 0, 32),
                        M("t", B::Struct, 0, 0, 0, 0, 0, 16), M("x", B::Float, 4, 0, 0, 1)},
                       "nest only one level"));
    CHECK(ExpectBuffer(format,
                       {M("s", B::Struct, 0, 0, 0, Top, 0, 4), M("x", B::Float, 1, 0, 0, 0)},
                       "explicit padding"));
    CHECK(ExpectBuffer(format,
                       {M("s", B::Struct, 0, 8, 0, Top, 0, 16), M("x", B::Float, 4, 0, 0, 0)},
                       "packing rule gives 0"));
    CHECK(ExpectBuffer(format, {}, "has no members"));
    // 이름 없는 전역.
    Case globals(ShaderStagePixel);
    globals.Out("SV_Target");
    globals.reflection.hasGlobals = true;
    CHECK(Expect(format, globals, "$Globals"));
}

TEST(ShaderBindingRules_LimitsUseTheJobFormat) {
    const Formats formats;
    // 공유 샘플러로 텍스처 17장: 128장 형식은 통과, 16장 형식은 그 형식만 오류(7.3절 (b)·(h)).
    Case textures(ShaderStagePixel);
    textures.Out("SV_Target");
    char names[17][16];
    for (uint32 index = 0; index < 17; ++index) {
        snprintf(names[index], sizeof(names[index]), "Layer%u", index);
        textures.Resource(ShaderResourceKind::SampledTexture, names[index], index);
    }

    textures.Resource(ShaderResourceKind::Sampler, "SharedWrapSampler", 0);
    CHECK(Expect(formats.d3d12, textures, nullptr));
    CHECK(Expect(formats.vulkan, textures, nullptr));
    CHECK(Expect(formats.d3d11, textures, nullptr));
    CHECK(
        Expect(formats.gles, textures, "sampled texture count 17 exceeds the GLES31_PC limit 16"));

    // D3D11은 텍스처와 버퍼가 t register 128개를 함께 쓴다.
    Case sharedRegisters(ShaderStagePixel);
    sharedRegisters.Out("SV_Target");
    sharedRegisters.Resource(ShaderResourceKind::SampledTexture, "Albedo", 0);
    sharedRegisters.Resource(ShaderResourceKind::Sampler, "AlbedoSampler", 0);
    sharedRegisters.Resource(ShaderResourceKind::StorageBufferRead, "Values", 127);
    CHECK(Expect(formats.d3d11, sharedRegisters, nullptr));
    sharedRegisters.Resource(ShaderResourceKind::StorageBufferRead, "MoreValues", 128);
    CHECK(Expect(formats.d3d12, sharedRegisters, nullptr));
    CHECK(Expect(formats.d3d11, sharedRegisters, "shader resource register end 129"));

    // render target 5개: GLES 형식(4)만 오류.
    Case targets(ShaderStagePixel);
    targets.Out("SV_Target", 0);
    targets.Out("SV_Target", 4);
    targets.Out("SV_Depth");
    CHECK(Expect(formats.d3d12, targets, nullptr));
    CHECK(Expect(formats.gles, targets, "render target count 5"));

    // PS 출력 SV_Coverage(masked coverage — Renderer 31.10절 RS8c1)는 모든 형식에서 받는다.
    Case coverage(ShaderStagePixel);
    coverage.Out("SV_Target", 0);
    coverage.Out("SV_Depth");
    coverage.Out("SV_Coverage");
    CHECK(Expect(formats.d3d12, coverage, nullptr));
    CHECK(Expect(formats.d3d11, coverage, nullptr));
    CHECK(Expect(formats.vulkan, coverage, nullptr));
    CHECK(Expect(formats.gles, coverage, nullptr));

    // PS UAV는 uavStages(CS) 밖이다. CS는 통과한다.
    Case pixelUav(ShaderStagePixel);
    pixelUav.Out("SV_Target");
    pixelUav.Resource(ShaderResourceKind::StorageBufferReadWrite, "Output", 0);
    CHECK(Expect(formats.d3d12, pixelUav, "uavStages"));
    // PS storage image(7.2절 13항 개정 88): pixelStorage를 요구한 PS job만 텍스처 storage image를
    // 받는다(형식 기능도 있어야 한다). 요구가 있어도 PS RW 버퍼는 그대로 오류다.
    Case pixelImage(ShaderStagePixel);
    pixelImage.Out("SV_Target");
    pixelImage.Resource(ShaderResourceKind::StorageImage, "Marks", 1);
    CHECK(Expect(formats.d3d12, pixelImage, "pixelStorage"));
    pixelImage.reflection.requiredFeatures = ShaderFeaturePixelStorage;
    CHECK(Expect(formats.d3d12, pixelImage, nullptr));
    CHECK(Expect(formats.d3d11, pixelImage, nullptr));
    CHECK(Expect(formats.vulkan, pixelImage, nullptr));
    CHECK(Expect(formats.gles, pixelImage, nullptr));
    ShaderFormatDefinition withoutStorage = formats.d3d12;
    withoutStorage.features &= ~ShaderFeaturePixelStorage;
    CHECK(Expect(withoutStorage, pixelImage, "pixelStorage"));
    pixelUav.reflection.requiredFeatures = ShaderFeaturePixelStorage;
    CHECK(Expect(formats.d3d12, pixelUav, "uavStages"));
    // 가속 구조 읽기(Docs/Design/RayScene 3장): rayQuery를 요구한 job이고 형식에도 있어야 한다.
    Case trace(ShaderStageCompute);
    trace.In("SV_DispatchThreadID");
    trace.Resource(ShaderResourceKind::StorageBufferRead, "RayScene", 0);
    trace.reflection.resources[0].shape = ShaderResourceShape::AccelerationStructure;
    CHECK(Expect(formats.d3d12, trace, "rayQuery"));
    trace.reflection.requiredFeatures = ShaderFeatureRayQuery;
    CHECK(Expect(formats.d3d12, trace, nullptr));
    CHECK(Expect(formats.vulkan, trace, nullptr));
    CHECK(Expect(formats.d3d11, trace, "rayQuery"));
    CHECK(Expect(formats.gles, trace, "rayQuery"));
    Case computeUav(ShaderStageCompute);
    computeUav.In("SV_DispatchThreadID");
    computeUav.Resource(ShaderResourceKind::StorageBufferReadWrite, "Output", 0);
    computeUav.Resource(ShaderResourceKind::StorageImage, "Image", 1);
    CHECK(Expect(formats.d3d12, computeUav, nullptr));

    // 루트 상수 144 byte는 128 상한 밖이다.
    Case root(ShaderStageVertex);
    root.Buffer("Draw", 0, {M("a", B::Float, 4, 0, 9)}, true);
    CHECK(Expect(formats.d3d12, root, "rootConstantBytes"));

    // 단계 사이 vec4 16개: D3D12(16 이상)는 통과, 한도가 작은 형식은 오류.
    Case interStage(ShaderStageVertex);
    interStage.Out("SV_Position");
    for (uint32 index = 0; index < 16; ++index) {
        interStage.Out("TEXCOORD", index);
    }

    const bool d3d12Fits = formats.d3d12.limits.interStageVectors >= 16;
    CHECK(Expect(formats.d3d12, interStage, d3d12Fits ? nullptr : "inter-stage vector count"));
    if (formats.gles.limits.interStageVectors < 16) {
        CHECK(Expect(formats.gles, interStage, "inter-stage vector count 16"));
    }

    // D3D register 번호도 상한 안이어야 한다(SPIRV-Cross 대체 경로의 s24 같은 값).
    Case highRegister(ShaderStagePixel);
    highRegister.Out("SV_Target");
    highRegister.Resource(ShaderResourceKind::SampledTexture, "Albedo", 0);
    highRegister.Resource(ShaderResourceKind::Sampler, "AlbedoSampler", 24);
    CHECK(Expect(formats.d3d11, highRegister, "sampler register end 25"));
    CHECK(Expect(formats.vulkan, highRegister, nullptr));
}

TEST(ShaderBindingRules_SemanticsPairsAndCollisions) {
    const Formats formats;
    const ShaderFormatDefinition& format = formats.d3d12;
    const auto vertexWith = [](const char* input, uint32 inputIndex, const char* output,
                               uint32 outputIndex) noexcept {
        Case test(ShaderStageVertex);
        test.In(input, inputIndex);
        test.Out("SV_Position");
        test.Out(output, outputIndex);
        return test;
    };
    CHECK(Expect(format, vertexWith("ATTRIBUTE", 15, "TEXCOORD", 15), nullptr));
    CHECK(Expect(format, vertexWith("POSITION", 0, "TEXCOORD", 0),
                 "vertex input semantic POSITION0"));
    CHECK(Expect(format, vertexWith("ATTRIBUTE", 16, "TEXCOORD", 0), "out of range"));
    CHECK(Expect(format, vertexWith("ATTRIBUTE", 0, "COLOR", 0), "vertex output semantic COLOR0"));
    CHECK(Expect(format, vertexWith("ATTRIBUTE", 0, "SV_RenderTargetArrayIndex", 0),
                 "vertexViewportLayerOutput"));
    Case twice = vertexWith("ATTRIBUTE", 1, "TEXCOORD", 0);
    twice.In("ATTRIBUTE", 1);
    CHECK(Expect(format, twice, "used twice"));
    // PS: SV_IsFrontFace 입력은 되고 SV_Target8은 오류.
    Case pixel(ShaderStagePixel);
    pixel.In("SV_Position");
    pixel.In("SV_IsFrontFace");
    pixel.In("TEXCOORD", 2);
    pixel.Out("SV_Target", 7);
    CHECK(Expect(format, pixel, nullptr));
    pixel.Out("SV_Target", 8);
    CHECK(Expect(format, pixel, "SV_Target8"));
    Case compute(ShaderStageCompute);
    compute.In("SV_GroupIndex");
    compute.In("SV_GroupID");
    CHECK(Expect(format, compute, nullptr));
    compute.In("SV_Position");
    CHECK(Expect(format, compute, "compute input"));

    // 짝 이름(9항).
    Case pairs(ShaderStagePixel);
    pairs.Out("SV_Target");
    pairs.Resource(ShaderResourceKind::SampledTexture, "Albedo", 0);
    pairs.Resource(ShaderResourceKind::Sampler, "LinearSampler", 0);
    CHECK(Expect(format, pairs, "sampler 'LinearSampler'"));
    Case reserved(ShaderStagePixel);
    reserved.Out("SV_Target");
    reserved.Resource(ShaderResourceKind::SampledTexture, "SharedWrap", 0);
    CHECK(Expect(format, reserved, "reserved shared sampler name"));
    Case bare(ShaderStagePixel);
    bare.Out("SV_Target");
    bare.Resource(ShaderResourceKind::Sampler, "Sampler", 0);
    CHECK(Expect(format, bare, "sampler 'Sampler'"));

    // binding 충돌·자원 배열·루트 상수 둘·이름.
    Case collision(ShaderStagePixel);
    collision.Out("SV_Target");
    collision.Resource(ShaderResourceKind::SampledTexture, "A", 3);
    collision.Resource(ShaderResourceKind::SampledTexture, "B", 3);
    CHECK(Expect(format, collision, "binding collision"));
    Case array(ShaderStagePixel);
    array.Out("SV_Target");
    array.Resource(ShaderResourceKind::SampledTexture, "A", 0);
    array.reflection.resources[0].count = 4;
    CHECK(Expect(format, array, "resource arrays"));
    Case roots(ShaderStageVertex);
    roots.Buffer("DrawA", 0, {M("a", B::Float, 4, 0)}, true);
    roots.Buffer("DrawB", 0, {M("a", B::Float, 4, 0)}, true);
    CHECK(Expect(format, roots, "at most one ROCKS_ROOT_CONSTANTS"));
    Case badName(ShaderStagePixel);
    badName.Out("SV_Target");
    badName.Resource(ShaderResourceKind::SampledTexture, "type.Texture", 0);
    CHECK(Expect(format, badName, "value 1 rules"));
    // 시맨틱 이름 나누기.
    const ShaderReflectedSignature split = SplitShaderSemantic("TEXCOORD12");
    CHECK(split.semantic == StringView("TEXCOORD") && split.index == 12);
    const ShaderReflectedSignature plain = SplitShaderSemantic("SV_Target");
    CHECK(plain.semantic == StringView("SV_Target") && plain.index == 0);
}

TEST(ShaderBindingRules_FeaturesOrderAndDebugBuffer) {
    const Formats formats;
    // VS layer·viewport 출력: job 요구 기능과 형식 기능 둘 다 있어야 한다(16.1절 SSD35).
    Case layer(ShaderStageVertex);
    layer.Out("SV_Position");
    layer.Out("SV_RenderTargetArrayIndex");
    layer.Out("SV_ViewportArrayIndex");
    CHECK(Expect(formats.d3d12, layer, "vertexViewportLayerOutput"));
    layer.reflection.requiredFeatures = ShaderFeatureVertexViewportLayerOutput;
    CHECK(Expect(formats.d3d12, layer, nullptr));
    CHECK(Expect(formats.vulkan, layer, nullptr));
    CHECK(Expect(formats.gles, layer, "vertexViewportLayerOutput"));
    Case pixelLayer(ShaderStagePixel);
    pixelLayer.reflection.requiredFeatures = ShaderFeatureVertexViewportLayerOutput;
    pixelLayer.In("SV_RenderTargetArrayIndex");
    CHECK(Expect(formats.d3d12, pixelLayer, "pixel input semantic"));
    // PS 표본 번호 입력: job 요구 기능과 형식 기능 둘 다 있어야 한다(7.2절 7항 개정 77).
    Case sampleIndex(ShaderStagePixel);
    sampleIndex.In("SV_Position");
    sampleIndex.In("SV_SampleIndex");
    sampleIndex.Out("SV_Target", 0);
    CHECK(Expect(formats.d3d12, sampleIndex, "sampleRateShading"));
    sampleIndex.reflection.requiredFeatures = ShaderFeatureSampleRateShading;
    CHECK(Expect(formats.d3d12, sampleIndex, nullptr));
    CHECK(Expect(formats.d3d11, sampleIndex, nullptr));
    CHECK(Expect(formats.vulkan, sampleIndex, nullptr));
    CHECK(Expect(formats.gles, sampleIndex, nullptr));
    Case vertexSample(ShaderStageVertex);
    vertexSample.reflection.requiredFeatures = ShaderFeatureSampleRateShading;
    vertexSample.In("SV_SampleIndex");
    vertexSample.Out("SV_Position");
    CHECK(Expect(formats.d3d12, vertexSample, "vertex input semantic"));

    // 단계 사이 마스크와 선언 순서(D3D signature — SSD37).
    Case ordered(ShaderStageVertex);
    ordered.Out("SV_Position");
    ordered.Out("TEXCOORD", 2);
    ordered.Out("TEXCOORD", 0);
    CHECK(Expect(formats.vulkan, ordered, nullptr));
    ordered.reflection.signatureOrdered = true;
    CHECK(Expect(formats.d3d12, ordered, "ascending n order"));
    Case ascending(ShaderStagePixel);
    ascending.reflection.signatureOrdered = true;
    ascending.In("SV_Position");
    ascending.In("TEXCOORD", 0);
    ascending.In("TEXCOORD", 2);
    ascending.Out("SV_Target");
    ShaderBindingLayout layout(TestAllocator());
    String diagnostics(TestAllocator());
    REQUIRE(
        NormalizeShaderReflection(formats.d3d12, ascending.reflection, {}, layout, diagnostics));
    CHECK(layout.interStageMask == 0b101);

    // PS 진단 버퍼(SSD34): 예약 위치·이름, 형식 기능, PS만, 상한·UAV 단계에 세지 않는다.
    const auto debugCase = [](uint32 stage, const char* name, bool reserved) noexcept {
        Case test(stage);
        if (stage == ShaderStagePixel) {
            test.Out("SV_Target");
        }

        test.Resource(ShaderResourceKind::StorageBufferReadWrite, name, 0);
        test.reflection.resources[0].debugBuffer = reserved;
        return test;
    };
    CHECK(Expect(formats.d3d12, debugCase(ShaderStagePixel, "RocksDebugBuffer", true), nullptr));
    CHECK(Expect(formats.vulkan, debugCase(ShaderStagePixel, "RocksDebugBuffer", true), nullptr));
    CHECK(Expect(formats.d3d11, debugCase(ShaderStagePixel, "RocksDebugBuffer", true),
                 "debugPixelUav"));
    CHECK(Expect(formats.d3d12, debugCase(ShaderStageVertex, "RocksDebugBuffer", true),
                 "debugPixelUav"));
    CHECK(
        Expect(formats.d3d12, debugCase(ShaderStagePixel, "RocksDebugBuffer", false), "reserved"));
    CHECK(Expect(formats.d3d12, debugCase(ShaderStagePixel, "Other", true), "reserved"));
    CHECK(Expect(formats.d3d12, debugCase(ShaderStagePixel, "Other", false), "uavStages"));
}

TEST(ShaderBindingRules_SpirvSamplerUses) {
    const Formats formats;
    const auto withUses = [](std::initializer_list<ShaderSamplerUse> uses) noexcept {
        Case test(ShaderStagePixel);
        test.Out("SV_Target");
        test.Resource(ShaderResourceKind::SampledTexture, "Albedo", 0);
        test.Resource(ShaderResourceKind::SampledTexture, "Noise", 1);
        test.Resource(ShaderResourceKind::Sampler, "AlbedoSampler", 0);
        test.Resource(ShaderResourceKind::Sampler, "SharedWrapSampler", 1);
        test.Resource(ShaderResourceKind::Sampler, "SharedClampSampler", 2);
        test.reflection.hasSamplerUses = true;
        for (const ShaderSamplerUse& use : uses) {
            CHECK(test.reflection.samplerUses.TryPushBack(use));
        }

        return test;
    };
    const Case good = withUses({{"Albedo", "AlbedoSampler"}, {"Noise", "SharedClampSampler"}});
    ShaderBindingLayout layout(TestAllocator());
    String diagnostics(TestAllocator());
    REQUIRE(NormalizeShaderReflection(formats.vulkan, good.reflection, {}, layout, diagnostics));
    CHECK(layout.resources[0].samplerSource == ShaderSamplerSource::Own &&
          layout.resources[1].samplerSource == ShaderSamplerSource::SharedClamp);
    CHECK(Expect(formats.vulkan,
                 withUses({{"Albedo", "AlbedoSampler"}, {"Albedo", "SharedWrapSampler"}}),
                 "exactly one sampler source"));
    CHECK(Expect(formats.vulkan,
                 withUses({{"Noise", "SharedWrapSampler"}, {"Noise", "SharedClampSampler"}}),
                 "exactly one sampler source"));
    CHECK(
        Expect(formats.vulkan, withUses({{"Noise", "AlbedoSampler"}}), "neither its own XSampler"));
}

TEST(ShaderBindingRules_MetalIndicesAndImageFormats) {
    // PS: 루트 상수, 구조화 UAV·storage image·상수 버퍼 둘·구조화 SRV, 텍스처 둘, 샘플러 둘(SSD39).
    ShaderBindingLayout layout(TestAllocator());
    layout.stage = ShaderStagePixel;
    layout.rootConstantBytes = 16;
    const auto add = [&](ShaderResourceKind kind, const char* name, uint16 slot) noexcept {
        ShaderBindingResource resource;
        resource.kind = kind;
        resource.name = StringView(name);
        resource.slot = slot;
        ShaderReflectedResource shaped;
        shaped.kind = kind;
        DefaultShape(shaped);
        resource.shape = shaped.shape;
        resource.component = shaped.component;
        resource.firstMember = static_cast<uint32>(layout.members.Size());
        if (kind == ShaderResourceKind::ConstantBuffer) {
            resource.constantBufferBytes = 16;
            resource.memberCount = 1;
            REQUIRE(layout.members.TryPushBack(ShaderBindingMember{StringView(name), 0, 16}));
        }

        REQUIRE(layout.resources.TryPushBack(resource));
    };
    add(ShaderResourceKind::ConstantBuffer, "View", 0);
    add(ShaderResourceKind::ConstantBuffer, "Pass", 1);
    add(ShaderResourceKind::SampledTexture, "Albedo", 5);
    add(ShaderResourceKind::SampledTexture, "Noise", 6);
    add(ShaderResourceKind::StorageBufferRead, "Lights", 2);
    add(ShaderResourceKind::StorageBufferReadWrite, "Output", 3);
    add(ShaderResourceKind::StorageImage, "Image", 4);
    add(ShaderResourceKind::Sampler, "AlbedoSampler", 7);
    add(ShaderResourceKind::Sampler, "SharedWrapSampler", 8);
    Array<MetalResourceBinding> bindings(TestAllocator());
    uint32 sizeIndex = 0;
    String diagnostics(TestAllocator());
    REQUIRE(AssignMetalBindingIndices(layout, bindings, sizeIndex, diagnostics));
    // buffer: 0 루트 상수, 1 Output, 2 Image(texture 2도), 3·4 상수 버퍼, 5 Lights, 6 크기 side
    // table.
    CHECK(sizeIndex == 6);
    const auto slotOf = [&](const char* name) noexcept {
        for (const ShaderBindingResource& resource : layout.resources) {
            if (resource.name == StringView(name)) {
                return static_cast<uint32>(resource.slot);
            }
        }

        return NoMetalIndex;
    };
    CHECK(slotOf("Output") == 1 && slotOf("Image") == 2 && slotOf("View") == 3 &&
          slotOf("Pass") == 4 && slotOf("Lights") == 5);
    // texture: UAV 번호(1·2)를 비우고 0, 3.
    CHECK(slotOf("Albedo") == 0 && slotOf("Noise") == 3);
    CHECK(slotOf("AlbedoSampler") == 0 && slotOf("SharedWrapSampler") == 1);
    REQUIRE(bindings.Size() == 10);
    CHECK(bindings[0].set == MetalPushConstantSet &&
          bindings[0].buffer == MetalRootConstantsBuffer);
    bool sawAlbedo = false;
    for (const MetalResourceBinding& binding : bindings) {
        if (binding.binding == 5) {
            sawAlbedo = binding.set == 1 && binding.texture == 0 && binding.buffer == NoMetalIndex;
        }
    }

    CHECK(sawAlbedo);
    // 결과 layout은 값 규칙((종류, slot) 순·멤버 범위)을 지킨다.
    Array<uint8> bytes(TestAllocator());
    CHECK(EncodeShaderBindingLayout(layout, bytes));
    // VS buffer 상한 21: 상수 버퍼 21개는 통과, 22개는 오류. CS는 30까지.
    const auto buffers = [&](uint32 stage, uint32 count) noexcept {
        ShaderBindingLayout many(TestAllocator());
        many.stage = stage;
        char names[40][8];
        for (uint32 index = 0; index < count; ++index) {
            snprintf(names[index], sizeof(names[index]), "B%u", index);
            ShaderBindingResource resource;
            resource.kind = ShaderResourceKind::ConstantBuffer;
            resource.name = StringView(names[index]);
            resource.slot = static_cast<uint16>(index);
            resource.constantBufferBytes = 16;
            CHECK(many.resources.TryPushBack(resource));
        }

        Array<MetalResourceBinding> out(TestAllocator());
        uint32 side = 0;
        String errors(TestAllocator());
        return AssignMetalBindingIndices(many, out, side, errors);
    };
    CHECK(buffers(ShaderStageVertex, 21));
    CHECK(!buffers(ShaderStageVertex, 22));
    CHECK(buffers(ShaderStageCompute, 30));
    CHECK(!buffers(ShaderStageCompute, 31));
    // 진단 버퍼는 buffer 22다.
    ShaderBindingLayout debug(TestAllocator());
    debug.stage = ShaderStagePixel;
    ShaderBindingResource buffer;
    buffer.kind = ShaderResourceKind::StorageBufferReadWrite;
    buffer.name = "RocksDebugBuffer";
    REQUIRE(debug.resources.TryPushBack(buffer));
    REQUIRE(AssignMetalBindingIndices(debug, bindings, sizeIndex, diagnostics));
    CHECK(debug.resources[0].slot == MetalDebugBuffer && bindings[0].set == SpirvDebugBufferSet);

    // ROCKS_IMAGE_FORMAT 원문 검사(SSD40).
    String errors(TestAllocator());
    CHECK(CheckStorageImageFormats("[[vk::image_format(\"rgba8\")]] RWTexture2D<float4> A;\n"
                                   "[[vk::image_format(\"r32ui\")]]\n  RWBuffer<uint> B;\n"
                                   "MyRWBuffer C; RWStructuredBuffer<uint> D;",
                                   errors));
    CHECK(!CheckStorageImageFormats("RWTexture2D<float4> A;", errors));
    CHECK(strstr(errors.CStr(), "ROCKS_IMAGE_FORMAT") != nullptr);
    CHECK(!CheckStorageImageFormats("[[vk::binding(0, 0)]] RWTexture3D<float> A;", errors));
    CHECK(!CheckStorageImageFormats("void F(RWTexture2DArray<float4> t) {}", errors));
    // 이어진 attribute 묶음 중 하나면 된다(RWTextureCube 표지, 16.1절 SH2g).
    CHECK(CheckStorageImageFormats(
        "[[vk::image_format(\"r32f\")]] [[vk::ext_decorate_string(5635, \"RocksTextureCube\")]]\n"
        "  RWTexture2DArray<float> Sky;",
        errors));
    CHECK(!CheckStorageImageFormats(
        "[[vk::binding(0, 0)]] [[vk::ext_decorate_string(5635, \"RocksTextureCube\")]] "
        "RWTexture2DArray<float> Sky;",
        errors));
    // 형식 지정 뒤 globallycoherent 한정자(개정 85)는 건너뛰고, 형식 지정이 없으면 여전히 오류다.
    CHECK(CheckStorageImageFormats(
        "[[vk::image_format(\"rg16f\")]] globallycoherent RWTexture2D<float2> Mip;", errors));
    CHECK(!CheckStorageImageFormats("globallycoherent RWTexture2D<float2> Mip;", errors));
    CHECK(!CheckStorageImageFormats(
        "[[vk::image_format(\"r32ui\")]] notgloballycoherent RWTexture2D<uint> Counter;", errors));
}

} // namespace shader_reflection_rules_tests_file
