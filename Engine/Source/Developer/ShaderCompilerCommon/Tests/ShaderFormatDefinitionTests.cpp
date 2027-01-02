#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>
#include <ContentHashing/ContentHasher.h>

using namespace rocks;
namespace shader_format_definition_tests_file {

using namespace rocks::shader;

// 셰이더 형식 정의·엔진 컴파일 프로필(Docs/Design/ShaderSystem 12.1절, P6a)의 저장소 파일과
// 스키마 검증 시험이다. 시험은 저장소 루트에서 돈다(Engine/Config/ShaderFormats). 음성 대조는
// 저장소 파일 byte에서 한 군데만 바꾼 입력으로 만든다.
namespace {

SystemAllocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 저장소의 <id>.json5 byte다.
Array<uint8> ReadConfig(const char* id) noexcept {
    Array<uint8> bytes(TestAllocator());
    char path[256];
    snprintf(path, sizeof(path), "%s/%s.json5", ShaderFormatDirectory, id);
    platform::File file;
    uint64 size = 0;
    if (file.Open(path, platform::FileOpenMode::ReadExisting) && file.Size(size) &&
        bytes.TryResize(static_cast<usize>(size))) {
        (void)file.ReadExact(bytes.Data(), bytes.Size());
    }

    (void)file.Close();
    return bytes;
}

// bytes에서 from이 정확히 한 번 나와야 하며 그것을 to로 바꾼 사본이다(아니면 빈 배열).
Array<uint8> Replace(const Array<uint8>& bytes, const char* from, const char* to) noexcept {
    Array<uint8> result(TestAllocator());
    const usize fromBytes = strlen(from);
    const usize toBytes = strlen(to);
    usize found = IndexNone;
    for (usize index = 0; index + fromBytes <= bytes.Size(); ++index) {
        if (memcmp(bytes.Data() + index, from, fromBytes) == 0) {
            if (found != IndexNone) {
                return result;
            }

            found = index;
        }
    }

    if (found == IndexNone) {
        return result;
    }

    const Span<const uint8> all = bytes.View();
    (void)result.TryAppend(Span<const uint8>(all.Data(), found));
    (void)result.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(to), toBytes));
    (void)result.TryAppend(
        Span<const uint8>(all.Data() + found + fromBytes, bytes.Size() - found - fromBytes));
    return result;
}

Span<const uint8> Text(const char* text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text), strlen(text));
}

// id 파일을 from → to로 바꿔 읽은 결과다. 바꿀 자리가 없으면 시험 자체가 틀렸으므로 REQUIRE한다.
struct Mutated {
    ShaderFormatStatus status;
    ShaderFormatDefinition definition;
};

bool Mutate(const char* id, const char* from, const char* to, Mutated& result) noexcept {
    const Array<uint8> original = ReadConfig(id);
    const Array<uint8> changed = Replace(original, from, to);
    if (changed.Size() == 0) {
        return false;
    }

    result.status = ParseShaderFormatDefinition(changed.View(), id, result.definition);
    return true;
}

bool FailsWith(const char* id, const char* from, const char* to, ShaderFormatErrorCode code,
               const char* path) noexcept {
    Mutated result;
    if (!Mutate(id, from, to, result)) {
        printf("  mutation anchor not found once in %s: %s\n", id, from);
        return false;
    }

    const bool matches = result.status.code == code && strcmp(result.status.path, path) == 0;
    if (!matches) {
        printf("  %s: %s -> got %s at '%s', want %s at '%s'\n", id, from,
               ShaderFormatErrorName(result.status.code), result.status.path,
               ShaderFormatErrorName(code), path);
    }

    return matches;
}

// 저장소 형식 정의 몇 개를 읽어 둔 묶음이다(엔진 컴파일 프로필은 개정 32에서 없앴다).
struct LoadedFormats {
    static constexpr usize Capacity = 8;

    bool Load(std::initializer_list<const char*> ids) noexcept {
        for (const char* id : ids) {
            if (count == Capacity ||
                !LoadShaderFormatDefinition(ShaderFormatDirectory, id, formats[count])) {
                return false;
            }

            ++count;
        }

        return true;
    }

    Span<const ShaderFormatDefinition> Formats() const noexcept {
        return Span<const ShaderFormatDefinition>(formats, count);
    }

    ShaderFormatDefinition formats[Capacity] = {};
    usize count = 0;
};

const ShaderFormatDefinition* Find(const LoadedFormats& loaded, const char* id) noexcept {
    for (const ShaderFormatDefinition& definition : loaded.Formats()) {
        if (definition.Id() == StringView(id)) {
            return &definition;
        }
    }

    return nullptr;
}

struct DirectoryScan {
    usize definitions = 0;
    usize failures = 0;
};

bool VisitConfig(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& scan = *static_cast<DirectoryScan*>(context);
    const StringView name(entry.name, entry.nameBytes);
    const StringView Extension = ShaderFormatFileExtension;
    if (!name.EndsWith(Extension, StringComparison::CaseSensitive)) {
        return true;
    }

    const StringView id(entry.name, entry.nameBytes - Extension.ByteCount());
    ShaderFormatDefinition definition;
    const ShaderFormatStatus loaded =
        LoadShaderFormatDefinition(ShaderFormatDirectory, id, definition);
    if (!loaded) {
        printf("  %.*s: %s at '%s' line %u\n", static_cast<int>(id.ByteCount()), id.Data(),
               ShaderFormatErrorName(loaded.code), loaded.path, loaded.line);
    }

    scan.failures += loaded ? 0 : 1;
    ++scan.definitions;
    return true;
}

} // namespace

TEST(ShaderFormat_RepositoryDirectoryParses) {
    // 모든 형식 정의(자리만 둔 둘 포함)가 파일 이름 = id로 읽힌다(엔진 컴파일 프로필 파일은 없다).
    DirectoryScan scan;
    REQUIRE(platform::PhysicalFileSystem().EnumerateDirectory(
        ShaderFormatDirectory, strlen(ShaderFormatDirectory), VisitConfig, &scan));
    CHECK(scan.definitions == 9u);
    CHECK(scan.failures == 0u);
}

TEST(ShaderFormat_WindowsFormatsCarryDecisionsAndMeasurements) {
    LoadedFormats profile;
    REQUIRE(profile.Load({"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5", "GLES31_PC", "GLES31_ANDROID"}));
    for (const ShaderFormatDefinition& format : profile.Formats()) {
        CHECK(format.state == ShaderFormatState::Supported);
        CHECK(format.CanProduceOn(ShaderHost::WindowsX64));
    }

    // 결정 3: D3D12 SM 6.6(S2: 이 기계 GPU·WARP는 Agility SDK 없이 6.8).
    const ShaderFormatDefinition* d3d12 = Find(profile, "D3D12_SM6");
    REQUIRE(d3d12 != nullptr);
    CHECK(d3d12->compiler.path == ShaderCompilerPath::DxcDxil);
    CHECK(d3d12->compiler.shaderModel == (ShaderVersion{6, 6}));
    CHECK((d3d12->deviceRequirements & DeviceRequiresD3D12ShaderModel6_6) != 0);
    CHECK((d3d12->features & ShaderFeatureWaveOperations) != 0);
    CHECK(d3d12->compiler.imageFormat == ImageFormatExpansion::Empty);
    // 개정 29(E8): typedUavLoad는 장치 보장 기능이고 D3D12만 장치 요구로 보장한다.
    CHECK((d3d12->features & ShaderFeatureTypedUavLoad) != 0);
    CHECK((d3d12->deviceRequirements & DeviceRequiresD3D12TypedUavLoadAdditionalFormats) != 0);
    CHECK(!IsRuntimeCheckedShaderFeature(ShaderFeatureTypedUavLoad));
    for (const char* id : {"D3D11_SM5", "VULKAN_SM5", "GLES31_PC", "GLES31_ANDROID"}) {
        const ShaderFormatDefinition* other = Find(profile, id);
        REQUIRE(other != nullptr);
        CHECK((other->features & ShaderFeatureTypedUavLoad) == 0);
    }

    CHECK(StringView(ImageFormatName(ImageFormatIndex("r11g11b10f"))) == "r11g11b10f");
    CHECK(StringView(ImageFormatName(ImageFormatIndex("r64ui"))) == "r64ui");
    CHECK(StringView(ImageFormatName(IndexNone)) == "unknown");

    // 결정 2: HLSL 2021은 D3D12·Vulkan·Metal 켬, D3D11 끔(D3D11의 2021 셰이더는 SPIRV-Cross 경로).
    const ShaderFormatDefinition* d3d11 = Find(profile, "D3D11_SM5");
    REQUIRE(d3d11 != nullptr);
    CHECK(d3d12->hlsl2021);
    CHECK(!d3d11->hlsl2021);
    CHECK(d3d11->compiler.fallbackPath == ShaderCompilerPath::DxcSpirvHlsl50Fxc);
    CHECK(d3d11->compiler.shaderModel == (ShaderVersion{5, 0}));
    CHECK(!d3d11->CanProduceOn(ShaderHost::MacosArm64));
    CHECK(Find(profile, "VULKAN_SM5")->hlsl2021);

    // SH0: ROCKS_IMAGE_FORMAT은 SPIR-V 경로에서 [[vk::image_format]], ESSL은 r11g11b10f를 받지
    // 않는다.
    const ShaderFormatDefinition* pc = Find(profile, "GLES31_PC");
    const ShaderFormatDefinition* android = Find(profile, "GLES31_ANDROID");
    REQUIRE(pc != nullptr && android != nullptr);
    CHECK(pc->compiler.imageFormat == ImageFormatExpansion::VkImageFormat);
    CHECK((pc->compiler.unsupportedImageFormats & (uint64{1} << ImageFormatIndex("r11g11b10f"))) !=
          0);
    CHECK(pc->compiler.esslVersion == 320u && android->compiler.esslVersion == 320u);
    // S12: 데스크톱 드라이버가 #version 320 es를 받으므로 미리보기도 320이고 클립 공간은
    // glClipControl(확장 요구)로 맞춘다.
    CHECK(!pc->compiler.fixupClipSpace && !pc->compiler.flipVertexY);
    CHECK(android->compiler.fixupClipSpace && android->compiler.flipVertexY);
    // 미리보기는 ES 3.2 셰이더를 받고(ES context 또는 데스크톱 core + ARB_ES3_2_compatibility)
    // 클립 공간을 glClipControl로 맞춘다(ARB·EXT — Renderer 31.10절 RS8c2). dual-source 블렌드는
    // 데스크톱 core 또는 GL_EXT_blend_func_extended다(Renderer 32.12절 RS9d1).
    CHECK(pc->deviceRequirements == (DeviceRequiresOpenGLES3_2 | DeviceRequiresGlClipControl |
                                     DeviceRequiresGlBlendFuncExtended));

    // 상한은 job 형식마다 따로다(7.2절 4항, 개정 13·14·17·93). 데스크톱 형식은 128이고
    // GLES는 16이다.
    const ShaderFormatDefinition* vulkan = Find(profile, "VULKAN_SM5");
    REQUIRE(vulkan != nullptr);
    CHECK(d3d12->limits.sampledTextures == 128u);
    CHECK(d3d11->limits.sampledTextures == 128u);
    CHECK(vulkan->limits.sampledTextures == 128u);
    CHECK(vulkan->limits.renderTargets == 8u);
    CHECK(pc->limits.sampledTextures == 16u && android->limits.sampledTextures == 16u);
    CHECK(pc->limits.renderTargets == 4u);
    CHECK(pc->limits.interStageVectors == 15u);
    CHECK(pc->limits.uniformVectors[0] == 256u && pc->limits.uniformVectors[1] == 224u &&
          pc->limits.uniformVectors[2] == 128u);
    CHECK(vulkan->limits.uniformVectors[0] == NoShaderLimit);
    for (const ShaderFormatDefinition& format : profile.Formats()) {
        CHECK(format.limits.samplers == 16u);
        CHECK(format.limits.uavStages == ShaderStageCompute);
        CHECK(format.limits.rootConstantBytes == 128u);
    }

    // 결정 12: VS layer·viewport 출력은 D3D12·Vulkan·D3D11(측정 S14: FXC vs_5_0이 받는다)(·Metal)에
    // 런타임 확인 기능으로 있고 GLES에는 없다.
    CHECK((d3d12->features & ShaderFeatureVertexViewportLayerOutput) != 0);
    CHECK((vulkan->features & ShaderFeatureVertexViewportLayerOutput) != 0);
    CHECK((d3d11->features & ShaderFeatureVertexViewportLayerOutput) != 0);
    CHECK((pc->features & ShaderFeatureVertexViewportLayerOutput) == 0);
    CHECK((android->features & ShaderFeatureVertexViewportLayerOutput) == 0);
    CHECK(IsRuntimeCheckedShaderFeature(ShaderFeatureVertexViewportLayerOutput));
    // 개정 77: PS 표본 번호 입력(표본 빈도 shading)은 모든 형식에 런타임 확인 기능으로 있다.
    const ShaderFormatDefinition* const all[] = {d3d12, vulkan, d3d11, pc, android};
    for (const ShaderFormatDefinition* format : all) {
        CHECK((format->features & ShaderFeatureSampleRateShading) != 0);
        // 개정 88: PS storage image 쓰기도 이 형식 모두에 런타임 확인 기능으로 있다(Metal은 없다).
        CHECK((format->features & ShaderFeaturePixelStorage) != 0);
    }

    // 다층 표면 화소 데이터는 데스크톱 형식 셋의 플랫폼 결정이다(LayeredSurface 8.4절 LS2c1).
    CHECK((d3d12->features & ShaderFeatureAdaptiveSurface) != 0);
    CHECK((d3d11->features & ShaderFeatureAdaptiveSurface) != 0);
    CHECK((vulkan->features & ShaderFeatureAdaptiveSurface) != 0);
    CHECK((pc->features & ShaderFeatureAdaptiveSurface) == 0);
    CHECK((android->features & ShaderFeatureAdaptiveSurface) == 0);
    CHECK(!IsRuntimeCheckedShaderFeature(ShaderFeatureAdaptiveSurface));
    // RayQuery는 D3D12와 Vulkan만 컴파일하고, 장치마다 달라 런타임 확인 기능이다(RayScene 3장).
    CHECK((d3d12->features & ShaderFeatureRayQuery) != 0);
    CHECK((vulkan->features & ShaderFeatureRayQuery) != 0);
    CHECK((d3d11->features & ShaderFeatureRayQuery) == 0);
    CHECK((pc->features & ShaderFeatureRayQuery) == 0);
    CHECK((android->features & ShaderFeatureRayQuery) == 0);
    CHECK(IsRuntimeCheckedShaderFeature(ShaderFeatureRayQuery));
    CHECK(IsRuntimeCheckedShaderFeature(ShaderFeaturePixelStorage));
    CHECK(IsRuntimeCheckedShaderFeature(ShaderFeatureSampleRateShading));
    CHECK(!IsRuntimeCheckedShaderFeature(ShaderFeatureCompute));
    CHECK(!IsRuntimeCheckedShaderFeature(ShaderFeatureWaveOperations));
    // wave 연산은 D3D12와 Vulkan이 장치 요구로 보장하고, 크기를 32로 고정하는 것은 장치마다 다르다
    // (Docs/Design/Polyte 13.6절).
    constexpr uint32 WaveFeatures = ShaderFeatureWaveOperations | ShaderFeatureWaveSize32;
    CHECK((d3d12->features & WaveFeatures) == WaveFeatures);
    CHECK((vulkan->features & WaveFeatures) == WaveFeatures);
    CHECK((vulkan->deviceRequirements & DeviceRequiresVulkanSubgroupOperations) != 0);
    CHECK((d3d11->features & WaveFeatures) == 0);
    CHECK((pc->features & WaveFeatures) == 0);
    CHECK((android->features & WaveFeatures) == 0);
    CHECK(IsRuntimeCheckedShaderFeature(ShaderFeatureWaveSize32));
}

TEST(ShaderFormat_MetalUsesSystemMetalTools) {
    LoadedFormats profile;
    REQUIRE(profile.Load({"METAL_SM5", "GLES31_ANDROID"}));
    CHECK(Find(profile, "GLES31_ANDROID")->CanProduceOn(ShaderHost::MacosArm64));
    const ShaderFormatDefinition* metal = Find(profile, "METAL_SM5");
    REQUIRE(metal != nullptr);
    CHECK((metal->features & ShaderFeatureVertexViewportLayerOutput) != 0);
    CHECK((metal->features & ShaderFeaturePixelStorage) == 0);
    CHECK((metal->features & ShaderFeatureAdaptiveSurface) == 0);
    CHECK((metal->features & ShaderFeatureRayQuery) == 0);
    CHECK(metal->hlsl2021);
    CHECK(metal->compiler.mslVersion == (ShaderVersion{2, 4}));
    // 결정 5: metallib은 Windows에서도 Apple Metal Developer Tools가 있으면 만든다.
    const ShaderHost hosts[] = {ShaderHost::MacosArm64, ShaderHost::WindowsX64};
    for (const ShaderHost host : hosts) {
        const ShaderFormatProducer* producer = metal->Producer(host);
        REQUIRE(producer != nullptr);
        REQUIRE(producer->systemToolCount == 1u);
        CHECK(strcmp(producer->systemTools[0]->name, MetalToolName) == 0);
    }
}

TEST(ShaderFormat_RejectsUnknownProperties) {
    // 최상위·중첩 객체의 모르는 속성, 그 경로에 쓰이지 않는 속성, 자리만 둔 형식의 컴파일 속성.
    CHECK(FailsWith("D3D12_SM6", "\"schema\": 1,", "\"schema\": 1, \"extra\": 0,",
                    ShaderFormatErrorCode::UnknownProperty, "extra"));
    CHECK(FailsWith("D3D12_SM6", "\"samplers\": 16,", "\"samplers\": 16, \"textureUnits\": 4,",
                    ShaderFormatErrorCode::UnknownProperty, "limits.textureUnits"));
    CHECK(FailsWith("D3D12_SM6", "\"shaderModel\": \"6_6\",",
                    "\"shaderModel\": \"6_6\", \"esslVersion\": 320,",
                    ShaderFormatErrorCode::UnknownProperty, "compiler.esslVersion"));
    CHECK(FailsWith("D3D12_SM6", "\"module\": \"ShaderFormatD3D\",",
                    "\"module\": \"ShaderFormatD3D\", \"name\": \"x\",",
                    ShaderFormatErrorCode::UnknownProperty, "processor.name"));
    // uniformVectors는 GLES 에뮬레이션만의 상한이다.
    CHECK(FailsWith("VULKAN_SM5", "\"rootConstantBytes\": 128",
                    "\"rootConstantBytes\": 128, \"uniformVectors\": { \"vertex\": 1, \"pixel\": "
                    "1, \"compute\": 1 }",
                    ShaderFormatErrorCode::UnknownProperty, "limits.uniformVectors"));
    CHECK(FailsWith("VULKAN_ANDROID", "\"backend\": \"Vulkan\"",
                    "\"backend\": \"Vulkan\", \"tools\": []",
                    ShaderFormatErrorCode::UnknownProperty, "tools"));
}

TEST(ShaderFormat_ToolsMustBeInToolTable) {
    CHECK(FailsWith("D3D12_SM6", "[\"DirectXShaderCompiler\"]",
                    "[\"DirectXShaderCompiler\", \"NoSuchTool\"]",
                    ShaderFormatErrorCode::UnknownTool, "tools"));
    // 대소문자를 구분한다.
    CHECK(FailsWith("D3D12_SM6", "[\"DirectXShaderCompiler\"]", "[\"directxshadercompiler\"]",
                    ShaderFormatErrorCode::UnknownTool, "tools"));
    CHECK(FailsWith("D3D12_SM6", "[\"DirectXShaderCompiler\"]",
                    "[\"DirectXShaderCompiler\", \"DirectXShaderCompiler\"]",
                    ShaderFormatErrorCode::DuplicateValue, "tools"));
    // 경로가 쓰는 도구가 목록에 없다(ESSL 경로는 SPIRV-Cross가 필요하다).
    CHECK(FailsWith("GLES31_PC", "\"SpirvTools\", \"SpirvCross\"]", "\"SpirvTools\"]",
                    ShaderFormatErrorCode::InvalidValue, "tools"));
    // system 도구는 형식 도구 목록에도 있어야 한다.
    CHECK(FailsWith("METAL_SM5", "\"SpirvCross\", \"MetalToolchain\"]", "\"SpirvCross\"]",
                    ShaderFormatErrorCode::InvalidValue, "producers.systemTools"));

    // 표 인자로 다른 도구 표를 줄 수 있다(빈 표면 모든 도구가 모른다).
    ShaderFormatDefinition definition;
    const Array<uint8> bytes = ReadConfig("D3D12_SM6");
    const ShaderFormatStatus empty = ParseShaderFormatDefinition(
        bytes.View(), "D3D12_SM6", definition, Span<const ShaderTool>());
    CHECK(empty.code == ShaderFormatErrorCode::UnknownTool);
}

TEST(ShaderFormat_RejectsInconsistentValues) {
    CHECK(FailsWith("D3D12_SM6", "\"id\": \"D3D12_SM6\"", "\"id\": \"D3D12_SM7\"",
                    ShaderFormatErrorCode::IdMismatch, "id"));
    CHECK(FailsWith("D3D12_SM6", "\"schema\": 1", "\"schema\": 2",
                    ShaderFormatErrorCode::UnsupportedSchema, "schema"));
    CHECK(FailsWith("D3D12_SM6", "\"backend\": \"D3D12\"", "\"backend\": \"D3D13\"",
                    ShaderFormatErrorCode::InvalidValue, "backend"));
    // backend와 경로는 2절 형식 표대로 짝이다.
    CHECK(FailsWith("D3D12_SM6", "\"backend\": \"D3D12\"", "\"backend\": \"D3D11\"",
                    ShaderFormatErrorCode::InvalidValue, "compiler.path"));
    // SH0: DXIL 경로에 [[vk::image_format]] 전개를 두면 DXC가 경고를 내므로 거부한다.
    CHECK(FailsWith("D3D12_SM6", "\"imageFormat\": \"Empty\"", "\"imageFormat\": \"VkImageFormat\"",
                    ShaderFormatErrorCode::InvalidValue, "compiler.imageFormat"));
    CHECK(FailsWith("D3D12_SM6", "\"shaderModel\": \"6_6\"", "\"shaderModel\": \"5_1\"",
                    ShaderFormatErrorCode::InvalidValue, "compiler.shaderModel"));
    CHECK(FailsWith("D3D12_SM6", "\"shaderModel\": \"6_6\"", "\"shaderModel\": \"6.6\"",
                    ShaderFormatErrorCode::InvalidValue, "compiler.shaderModel"));
    CHECK(FailsWith("GLES31_PC", "\"esslVersion\": 320", "\"esslVersion\": 310",
                    ShaderFormatErrorCode::InvalidValue, "compiler.esslVersion"));
    CHECK(FailsWith("GLES31_PC", "\"esslVersion\": 320", "\"esslVersion\": \"320\"",
                    ShaderFormatErrorCode::WrongType, "compiler.esslVersion"));
    CHECK(FailsWith("GLES31_PC", "\"fixupClipSpace\": false,", "",
                    ShaderFormatErrorCode::MissingProperty, "compiler.fixupClipSpace"));
    CHECK(FailsWith("GLES31_PC", "[\"r11g11b10f\"]", "[\"r11g11b10\"]",
                    ShaderFormatErrorCode::InvalidValue, "compiler.unsupportedImageFormats"));
    CHECK(FailsWith("D3D12_SM6", "\"rootConstantBytes\": 128", "\"rootConstantBytes\": 132",
                    ShaderFormatErrorCode::InvalidValue, "limits.rootConstantBytes"));
    CHECK(FailsWith("D3D12_SM6", "\"rootConstantBytes\": 128", "\"rootConstantBytes\": 126",
                    ShaderFormatErrorCode::InvalidValue, "limits.rootConstantBytes"));
    CHECK(FailsWith("D3D12_SM6", "\"renderTargets\": 8", "\"renderTargets\": 9",
                    ShaderFormatErrorCode::InvalidValue, "limits.renderTargets"));
    CHECK(FailsWith("D3D12_SM6", "\"stages\": [\"vertex\", \"pixel\", \"compute\"]",
                    "\"stages\": [\"vertex\", \"vertex\"]", ShaderFormatErrorCode::DuplicateValue,
                    "stages"));
    CHECK(FailsWith("D3D12_SM6", "\"stages\": [\"vertex\", \"pixel\", \"compute\"]",
                    "\"stages\": [\"vertex\", \"pixel\"]", ShaderFormatErrorCode::InvalidValue,
                    "limits.uavStages"));
    CHECK(FailsWith("D3D12_SM6", "[{ \"host\": \"windows-x64\" }]",
                    "[{ \"host\": \"windows-x64\" }, { \"host\": \"windows-x64\" }]",
                    ShaderFormatErrorCode::DuplicateValue, "producers.host"));
    CHECK(FailsWith("D3D12_SM6", "[{ \"host\": \"windows-x64\" }]", "[{ \"host\": \"linux-x64\" }]",
                    ShaderFormatErrorCode::InvalidValue, "producers.host"));

    ShaderFormatDefinition definition;
    const ShaderFormatStatus broken =
        ParseShaderFormatDefinition(Text("{ \"schema\": 1, "), "", definition);
    CHECK(broken.code == ShaderFormatErrorCode::InvalidJson && broken.line == 1u);
    // JSON5로 읽는다(주석·따옴표 없는 키·끝 쉼표는 문법 오류가 아니고 값 검사로 넘어간다).
    const ShaderFormatStatus json5 =
        ParseShaderFormatDefinition(Text("// c\n{ schema: 1, }"), "", definition);
    CHECK(json5.code != ShaderFormatErrorCode::None &&
          json5.code != ShaderFormatErrorCode::InvalidJson);
    const ShaderFormatStatus missing =
        LoadShaderFormatDefinition(ShaderFormatDirectory, "NO_SUCH", definition);
    CHECK(missing.code == ShaderFormatErrorCode::ReadFailed);
    // id는 파일 이름이 되므로 경로 구분자를 받지 않는다.
    const ShaderFormatStatus traversal =
        LoadShaderFormatDefinition(ShaderFormatDirectory, "../D3D12_SM6", definition);
    CHECK(traversal.code == ShaderFormatErrorCode::InvalidValue);
}

TEST(ShaderFormat_PlatformClassFollowsUeDataDrivenFlags) {
    // 16.5절 SSD89: UE DDSPI bIsMobile·bIsPC·bIsConsole처럼 독립 집합이다(GLES31_PC는 UE
    // OPENGL_PCES3_1과 같이 Pc·Mobile 둘 다).
    LoadedFormats loaded;
    REQUIRE(loaded.Load(
        {"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5", "METAL_SM5", "GLES31_PC", "GLES31_ANDROID"}));
    for (const char* id : {"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5", "METAL_SM5"}) {
        const ShaderFormatDefinition* desktop = Find(loaded, id);
        REQUIRE(desktop != nullptr);
        CHECK(desktop->platformClasses == ShaderPlatformClassPc);
        CHECK(MakeShaderFormatFacts(*desktop).platformClasses == ShaderPlatformClassPc);
    }

    CHECK(Find(loaded, "GLES31_PC")->platformClasses ==
          (ShaderPlatformClassPc | ShaderPlatformClassMobile));
    CHECK(Find(loaded, "GLES31_ANDROID")->platformClasses == ShaderPlatformClassMobile);

    // 음성 대조: 없음, 어휘 밖(대소문자 구분), 중복, OpenGL ES 형식의 Mobile 빠짐.
    CHECK(FailsWith("D3D12_SM6", "  \"platformClass\": [\"Pc\"],\n", "",
                    ShaderFormatErrorCode::MissingProperty, "platformClass"));
    CHECK(FailsWith("D3D12_SM6", "\"platformClass\": [\"Pc\"]", "\"platformClass\": [\"PC\"]",
                    ShaderFormatErrorCode::InvalidValue, "platformClass"));
    CHECK(FailsWith("D3D12_SM6", "\"platformClass\": [\"Pc\"]",
                    "\"platformClass\": [\"Pc\", \"Pc\"]", ShaderFormatErrorCode::DuplicateValue,
                    "platformClass"));
    CHECK(FailsWith("GLES31_ANDROID", "\"platformClass\": [\"Mobile\"]",
                    "\"platformClass\": [\"Pc\"]", ShaderFormatErrorCode::InvalidValue,
                    "platformClass"));
    // 대조: 빈 집합(UE VULKAN_SM5_ANDROID처럼 셋 다 없음)과 Console은 받는다.
    Mutated empty;
    REQUIRE(Mutate("VULKAN_SM5", "\"platformClass\": [\"Pc\"]", "\"platformClass\": []", empty));
    CHECK(empty.status && empty.definition.platformClasses == 0u);
    Mutated console;
    REQUIRE(Mutate("D3D12_SM6", "\"platformClass\": [\"Pc\"]", "\"platformClass\": [\"Console\"]",
                   console));
    CHECK(console.status && console.definition.platformClasses == ShaderPlatformClassConsole);
}

TEST(ShaderFormat_DefinitionDigestFollowsFileBytes) {
    // job 키 3항 입력: 같은 byte는 같은 SHA-256, 값 하나·공백 하나만 바뀌어도 다른 SHA-256이다.
    const Array<uint8> original = ReadConfig("VULKAN_SM5");
    ShaderFormatDefinition first;
    ShaderFormatDefinition again;
    REQUIRE(ParseShaderFormatDefinition(original.View(), "VULKAN_SM5", first));
    REQUIRE(ParseShaderFormatDefinition(original.View(), "VULKAN_SM5", again));
    CHECK(first.hash == again.hash);
    CHECK(first.hash == ContentHasher::Hash(original.View()));

    const char* const changes[][2] = {
        {"\"storageImages\": 8,", "\"storageImages\": 7,"},
        {"\"hlsl2021\": true", "\"hlsl2021\": false"},
        {"\"version\": 7 }", "\"version\": 8 }"},
        {"\"bindingConvention\": 1,", "\"bindingConvention\":  1,"},
    };
    for (const auto& change : changes) {
        const Array<uint8> changed = Replace(original, change[0], change[1]);
        REQUIRE(changed.Size() > 0);
        ShaderFormatDefinition definition;
        REQUIRE(ParseShaderFormatDefinition(changed.View(), "VULKAN_SM5", definition));
        CHECK(!(definition.hash == first.hash));
    }
}

// 기능 등급(12.1절 개정 73, 머티리얼 MSR9)은 DXC 셰이더 모델과 따로다: VULKAN_SM5·METAL_SM5는 DXC
// 6_0으로 컴파일하지만 UE처럼 SM5 등급이다(SP_VULKAN_SM5·SP_METAL_SM5 = ERHIFeatureLevel::SM5).
TEST(ShaderFormat_CapabilityTierIsSeparateFromShaderModel) {
    LoadedFormats loaded;
    REQUIRE(loaded.Load(
        {"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5", "METAL_SM5", "GLES31_PC", "GLES31_ANDROID"}));
    const struct {
        const char* id;
        ShaderCapabilityTier tier;
    } expected[] = {{"D3D12_SM6", ShaderCapabilityTier::Sm6},
                    {"D3D11_SM5", ShaderCapabilityTier::Sm5},
                    {"VULKAN_SM5", ShaderCapabilityTier::Sm5},
                    {"METAL_SM5", ShaderCapabilityTier::Sm5},
                    {"GLES31_PC", ShaderCapabilityTier::Mobile},
                    {"GLES31_ANDROID", ShaderCapabilityTier::Mobile}};
    for (const auto& entry : expected) {
        const ShaderFormatDefinition* definition = Find(loaded, entry.id);
        REQUIRE(definition != nullptr);
        CHECK(definition->capabilityTier == entry.tier);
        CHECK(MakeShaderFormatFacts(*definition).capabilityTier == entry.tier);
    }

    CHECK(Find(loaded, "VULKAN_SM5")->compiler.shaderModel.major == 6);

    // 음성 대조: 없음, 어휘 밖, Mobile 분류인데 Mobile 등급이 아님, 데스크톱인데 Mobile 등급,
    // 셰이더 모델 5인데 Sm6.
    CHECK(FailsWith("D3D12_SM6", "  \"capabilityTier\": \"Sm6\",\n", "",
                    ShaderFormatErrorCode::MissingProperty, "capabilityTier"));
    CHECK(FailsWith("D3D12_SM6", "\"capabilityTier\": \"Sm6\"", "\"capabilityTier\": \"SM6\"",
                    ShaderFormatErrorCode::InvalidValue, "capabilityTier"));
    CHECK(FailsWith("GLES31_PC", "\"capabilityTier\": \"Mobile\"", "\"capabilityTier\": \"Sm5\"",
                    ShaderFormatErrorCode::InvalidValue, "capabilityTier"));
    CHECK(FailsWith("VULKAN_SM5", "\"capabilityTier\": \"Sm5\"", "\"capabilityTier\": \"Mobile\"",
                    ShaderFormatErrorCode::InvalidValue, "capabilityTier"));
    CHECK(FailsWith("D3D11_SM5", "\"capabilityTier\": \"Sm5\"", "\"capabilityTier\": \"Sm6\"",
                    ShaderFormatErrorCode::InvalidValue, "capabilityTier"));
}

// dual-source 블렌드 형식 사실(Renderer 32.12절 RS9d1 — UE DDSPI bSupportsDualSourceBlending)은
// Android 형식만 거짓이고, Vulkan·OpenGL 형식은 장치 요구로 장치 기능을 보장한다.
TEST(ShaderFormat_DualSourceBlendingIsGuaranteedByDeviceRequirements) {
    LoadedFormats loaded;
    REQUIRE(loaded.Load({"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5", "METAL_SM5", "METAL_IOS",
                         "METAL_IOS_SIM", "GLES31_PC", "GLES31_ANDROID"}));
    const struct {
        const char* id;
        bool dualSourceBlending;
        uint32 requirement;
    } expected[] = {{"D3D12_SM6", true, 0u},
                    {"D3D11_SM5", true, 0u},
                    {"VULKAN_SM5", true, DeviceRequiresVulkanDualSrcBlend},
                    {"METAL_SM5", true, 0u},
                    {"METAL_IOS", true, 0u},
                    {"METAL_IOS_SIM", true, 0u},
                    {"GLES31_PC", true, DeviceRequiresGlBlendFuncExtended},
                    {"GLES31_ANDROID", false, 0u}};
    for (const auto& entry : expected) {
        const ShaderFormatDefinition* definition = Find(loaded, entry.id);
        REQUIRE(definition != nullptr);
        CHECK(definition->dualSourceBlending == entry.dualSourceBlending);
        CHECK(MakeShaderFormatFacts(*definition).dualSourceBlending == entry.dualSourceBlending);
        CHECK((definition->deviceRequirements & entry.requirement) == entry.requirement);
    }

    CHECK((Find(loaded, "GLES31_ANDROID")->deviceRequirements &
           DeviceRequiresGlBlendFuncExtended) == 0);

    // PC Vulkan 형식은 픽셀 셰이더 storage 쓰기를 장치 요구로 보장한다(VirtualShadows VSD13).
    CHECK((Find(loaded, "VULKAN_SM5")->deviceRequirements & DeviceRequiresVulkanFragmentStores) !=
          0);

    // 음성 대조: 없음, bool 아님, 장치 요구 없이 참(Vulkan·OpenGL).
    CHECK(FailsWith("D3D12_SM6", "  \"dualSourceBlending\": true,\n", "",
                    ShaderFormatErrorCode::MissingProperty, "dualSourceBlending"));
    CHECK(FailsWith("D3D12_SM6", "\"dualSourceBlending\": true", "\"dualSourceBlending\": 1",
                    ShaderFormatErrorCode::WrongType, "dualSourceBlending"));
    CHECK(FailsWith("VULKAN_SM5", ", \"VULKAN_DUAL_SRC_BLEND\"", "",
                    ShaderFormatErrorCode::InvalidValue, "deviceRequirements"));
    CHECK(FailsWith("GLES31_PC", ", \"GL_blend_func_extended\"", "",
                    ShaderFormatErrorCode::InvalidValue, "deviceRequirements"));
}
} // namespace shader_format_definition_tests_file
