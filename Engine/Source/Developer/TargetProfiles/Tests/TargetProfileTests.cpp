#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <HostConfig/HostSettings.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Meta/GeneratedType.h>
#include <TargetProfiles/TargetProfile.generated.h>
#include <TargetProfiles/TargetProfile.h>
#include <TargetProfiles/TargetProfiles.module.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <string.h>

// 대상 프로파일 시험이다(Docs/Design/AssetSystem 10.3절 1항·10.3.1절 A4f1 — AssetCooker 없이
// TargetProfiles 단독): 셰이더 칸 구조 검증(어휘·중복·상한·형식 목록·키·형식 id 문법·전역
// 중복·셰이더 없는 프로파일), Map Replace(프로젝트가 한 backend만 적으면 형식 Map 전체 교체)와 LOD
// 그룹 키별 병합(필드 플래그), 프로젝트 층 생략, 설정 JSON 층 도우미의 단계, 호스트 프로파일, 엔진
// 파일 셋, 프로파일 id 목록.
using namespace rocks;
namespace target_profile_tests_file {

using reflection_text::TextDiagnostics;
using rocks::asset_database_test::MemoryFileSystem;

namespace {

constexpr StringView Root = "profiles";
constexpr StringView EngineDirectory = "profiles/Engine";
constexpr StringView ProjectDirectory = "profiles/Project";

Span<const uint8> Text(const char* text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text), strlen(text));
}

struct ProfileScene {
    ProfileScene() noexcept
        : types(allocator), registration(types, allocator),
          objects(allocator, types, ContextId{0x5452474550ull, 1}), files(allocator, Root) {
        registered =
            static_cast<bool>(generated::TargetProfiles::RegisterModuleTypes(registration));
    }

    ~ProfileScene() noexcept {
        CHECK(registration.Unregister());
    }

    bool Ready() const noexcept {
        return registered && files.Ready();
    }

    TargetProfileContext Context(bool project = true) noexcept {
        TargetProfileContext context;
        context.allocator = &allocator;
        context.files = &files;
        context.registry = &objects;
        context.access = objects.OwnerAccess();
        context.types = &types;
        context.engineConfigDirectory = EngineDirectory;
        context.projectConfigDirectory = project ? ProjectDirectory : StringView{};
        return context;
    }

    bool Write(StringView relative, const char* text) noexcept {
        files.Remove(relative);
        return files.AddFile(relative, Text(text));
    }

    Result<void> Read(StringView id, TargetProfile& out, TargetProfileFailure& failure,
                      bool project = true) noexcept {
        TextDiagnostics diagnostics(allocator);
        return ReadTargetProfile(Context(project), id, out, diagnostics, &failure);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    MemoryFileSystem files;
    bool registered = false;
};

// 이 소스 파일 경로에서 저장소의 Engine/Config 경로를 만든다.
String EngineConfigFromSource(Allocator& allocator) noexcept {
    StringView file = __FILE__;
    String path(allocator);
    // .../Engine/Source/Developer/TargetProfiles/Tests/TargetProfileTests.cpp → .../Engine
    usize cut = file.ByteCount();
    constexpr int LevelsToEngine = 5;
    for (int level = 0; level < LevelsToEngine; ++level) {
        while (cut > 0 && file.Data()[cut - 1] != '/' && file.Data()[cut - 1] != '\\') {
            --cut;
        }

        if (cut > 0) {
            --cut;
        }
    }

    CHECK(path.TryAppend(StringView(file.Data(), cut)) && path.TryAppend("/Config"));
    return path;
}

} // namespace

// Replace: 프로젝트가 형식 Map을 적으면 Map 전체를 바꾼다(한 backend만 적고 backend 목록은 그대로면
// 빠진 backend의 형식 목록이 없어 거부 — 반쪽만 덮이지 않는다). LOD 그룹 표는 키별 병합이다.
// 프로젝트 층이 없는 문맥(빈 디렉터리)은 엔진 파일만 읽는다.
TEST(TargetProfile_ShaderFieldsReplaceAndLodMerge) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5",
                        "{\"graphicsBackends\": [\"D3D12\", \"Vulkan\"], \"shaderFormats\": "
                        "{\"D3D12\": {\"formats\": [\"D3D12_SM6\"]}, "
                        "\"Vulkan\": {\"formats\": [\"VULKAN_SM5\", \"VULKAN_SM6\"]}}, "
                        "\"textureLodGroups\": {\"World\": {\"maxLodSize\": 16384}, "
                        "\"UI\": {\"mipGenSettings\": \"NoMipmaps\"}, "
                        "\"Character\": {\"mipGenSettings\": \"Sharpen5\"}, "
                        "\"Effects\": {\"mipGenSettings\": \"Blur3\"}, "
                        "\"Skybox\": {\"mipGenSettings\": \"Angular\"}}}"));
    TargetProfile profile(scene.allocator);
    TargetProfileFailure failure;
    // 그룹의 Sharpen·Blur·Angular는 받는다(12.18 TP1).
    REQUIRE(scene.Read("Windows", profile, failure));
    CHECK(profile.textureLodGroups.Find(TextureGroup::Character)->mipGenSettings ==
          TextureMipGenSettings::Sharpen5);
    CHECK(profile.graphicsBackends.Size() == 2 && profile.shaderFormats.Count() == 2);
    const ShaderFormatList* vulkan = profile.shaderFormats.Find(StringView("Vulkan"));
    CHECK(vulkan != nullptr && vulkan->formats.Size() == 2);

    // 프로젝트가 형식 Map을 한 backend만 적는다 → Map 통째 교체 → Vulkan 형식 목록 없음.
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderFormats\": {\"D3D12\": {\"formats\": [\"D3D12_SM5\"]}}}"));
    CHECK(!scene.Read("Windows", profile, failure) &&
          failure.field == TargetProfileField::ShaderFormats && failure.index == 1 &&
          failure.code == AssetDiagnosticCode::InvalidSetting);

    // backend 목록과 형식 Map을 함께 덮으면 받는다. LOD 그룹은 키별 병합(엔진 그룹 유지).
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": "
                        "{\"D3D12\": {\"formats\": [\"D3D12_SM5\"]}}, "
                        "\"textureLodGroups\": {\"World\": {\"lodBias\": 1}}}"));
    REQUIRE(scene.Read("Windows", profile, failure));
    CHECK(profile.graphicsBackends.Size() == 1 && profile.shaderFormats.Count() == 1 &&
          profile.shaderFormats.Find(StringView("D3D12"))->formats[0].View() == "D3D12_SM5");
    const TextureLodGroup* world = profile.textureLodGroups.Find(TextureGroup::World);
    REQUIRE(world != nullptr);
    CHECK(world->maxLodSize == 16384 && world->lodBias == 1 &&
          profile.textureLodGroups.Find(TextureGroup::UI) != nullptr);

    // 프로젝트 층 없음(빈 디렉터리)은 엔진 값 그대로다.
    REQUIRE(scene.Read("Windows", profile, failure, false));
    CHECK(profile.graphicsBackends.Size() == 2);
}

// 셰이더 칸 구조 검증(위반마다 칸·번호)과 받는 경계(셰이더 없는 프로파일·어휘 다섯).
TEST(TargetProfile_ShaderChecks) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    struct Case {
        const char* text;
        TargetProfileField field;
        uint32 index;
    };
    const Case rejects[] = {
        {"{\"graphicsBackends\": [\"DX12\"], \"shaderFormats\": {}}",
         TargetProfileField::GraphicsBackends, 0},
        {"{\"graphicsBackends\": [\"D3D12\", \"D3D12\"], \"shaderFormats\": "
         "{\"D3D12\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::GraphicsBackends, 1},
        {"{\"graphicsBackends\": [\"D3D12\", \"D3D12\", \"D3D12\", \"D3D12\", \"D3D12\", "
         "\"D3D12\", \"D3D12\", \"D3D12\", \"D3D12\"]}",
         TargetProfileField::GraphicsBackends, 8},
        {"{\"graphicsBackends\": [\"D3D12\"]}", TargetProfileField::ShaderFormats, 0},
        {"{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": {\"D3D12\": {\"formats\": []}}}",
         TargetProfileField::ShaderFormats, 0},
        {"{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": "
         "{\"D3D12\": {\"formats\": [\"A\"]}, \"Vulkan\": {\"formats\": [\"B\"]}}}",
         TargetProfileField::ShaderFormats, 1},
        {"{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": "
         "{\"D3D12\": {\"formats\": [\"d3d12_sm6\"]}}}",
         TargetProfileField::ShaderFormats, 0},
        {"{\"graphicsBackends\": [\"D3D12\", \"D3D11\"], \"shaderFormats\": "
         "{\"D3D12\": {\"formats\": [\"SAME\"]}, \"D3D11\": {\"formats\": [\"SAME\"]}}}",
         TargetProfileField::ShaderFormats, 1},
        {"{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": "
         "{\"D3D12\": {\"formats\": [\"X\", \"X\"]}}}",
         TargetProfileField::ShaderFormats, 0},
        {"{\"graphicsBackends\": [\"D3D12\"], \"shaderFormats\": {\"D3D12\": {\"formats\": "
         "[\"F0\", \"F1\", \"F2\", \"F3\", \"F4\", \"F5\", \"F6\", \"F7\", \"F8\", \"F9\", "
         "\"F10\", \"F11\", \"F12\", \"F13\", \"F14\", \"F15\", \"F16\"]}}}",
         TargetProfileField::ShaderFormats, 0},
        {"{\"graphicsBackends\": [], \"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::ShaderFormats, 0},
        // 미리보기 backend(Renderer 31.10절 RS8c2): 셰이더 없는 프로필, 어휘 밖, 중복, 출시와 겹침,
        // 두 목록 합 상한, 형식 목록 없음(이어 센 번호 1), 전역 형식 중복(이어 센 번호 1).
        {"{\"previewGraphicsBackends\": [\"OpenGL\"], \"shaderFormats\": {}}",
         TargetProfileField::PreviewGraphicsBackends, 0},
        {"{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"GL\"], "
         "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::PreviewGraphicsBackends, 0},
        {"{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"OpenGL\", "
         "\"OpenGL\"], \"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}, "
         "\"OpenGL\": {\"formats\": [\"B\"]}}}",
         TargetProfileField::PreviewGraphicsBackends, 1},
        {"{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"D3D12\"], "
         "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::PreviewGraphicsBackends, 0},
        {"{\"graphicsBackends\": [\"D3D12\", \"D3D11\", \"Vulkan\", \"Metal\", \"OpenGL\"], "
         "\"previewGraphicsBackends\": [\"OpenGL\", \"OpenGL\", \"OpenGL\", \"OpenGL\"], "
         "\"shaderFormats\": {}}",
         TargetProfileField::PreviewGraphicsBackends, 3},
        {"{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"OpenGL\"], "
         "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::ShaderFormats, 1},
        {"{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"OpenGL\"], "
         "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}, "
         "\"OpenGL\": {\"formats\": [\"A\"]}}}",
         TargetProfileField::ShaderFormats, 1},
    };
    for (const Case& item : rejects) {
        REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", item.text));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        auto read = scene.Read("Windows", profile, failure);
        CHECK(!read && read.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSetting && failure.field == item.field &&
              failure.index == item.index && failure.file == TargetProfileFile::None);
    }

    const char* accepted[] = {
        "{}",
        "{\"graphicsBackends\": [], \"shaderFormats\": {}}",
        "{\"graphicsBackends\": [\"D3D12\", \"D3D11\", \"Vulkan\", \"Metal\", \"OpenGL\"], "
        "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}, \"D3D11\": {\"formats\": [\"B\"]}, "
        "\"Vulkan\": {\"formats\": [\"C\"]}, \"Metal\": {\"formats\": [\"D\"]}, "
        "\"OpenGL\": {\"formats\": [\"E_0\"]}}}",
        "{\"graphicsBackends\": [\"D3D12\"], \"previewGraphicsBackends\": [\"OpenGL\"], "
        "\"shaderFormats\": {\"D3D12\": {\"formats\": [\"A\"]}, "
        "\"OpenGL\": {\"formats\": [\"GLES31_PC\"]}}}",
    };
    for (const char* text : accepted) {
        REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", text));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        CHECK(scene.Read("Windows", profile, failure));
    }

    CHECK(IsKnownGraphicsBackend("Metal") && !IsKnownGraphicsBackend("metal") &&
          !IsKnownGraphicsBackend(""));
    char longId[ShaderFormatIdMaxBytes + 2] = {};
    memset(longId, 'A', ShaderFormatIdMaxBytes + 1);
    CHECK(IsValidShaderFormatId(StringView(longId, ShaderFormatIdMaxBytes)) &&
          !IsValidShaderFormatId(longId) && !IsValidShaderFormatId("A-B") &&
          !IsValidShaderFormatId(""));
}

// 오디오 쿠킹 칸(Docs/Design/AudioSystem 3.39.1절): 기본값은 UE 기본(끔·48/32/24/12/8 kHz·배수 1),
// 프로젝트가 칸 하나만 덮으면 나머지는 엔진 값이다(struct 병합). rate는 0 또는 [8000, 192000],
// 배수는 0 이상이어야 한다(index = 칸 번호).
TEST(TargetProfile_AudioCookFields) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure, false));
        const AudioCookOverrides& audio = profile.audioCook;
        CHECK(!audio.resampleForDevice && audio.maxSampleRate == 48000 &&
              audio.highSampleRate == 32000 && audio.mediumSampleRate == 24000 &&
              audio.lowSampleRate == 12000 && audio.minSampleRate == 8000 &&
              audio.compressionQualityModifier == 1.0f);
    }

    REQUIRE(
        scene.Write("Engine/TargetProfiles/Windows.json5",
                    "{\"audioCook\": {\"resampleForDevice\": true, \"highSampleRate\": 22050}}"));
    REQUIRE(scene.Write(
        "Project/TargetProfiles/Windows.json5",
        "{\"audioCook\": {\"lowSampleRate\": 0, \"compressionQualityModifier\": 0.5}}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        const AudioCookOverrides& audio = profile.audioCook;
        CHECK(audio.resampleForDevice && audio.highSampleRate == 22050 &&
              audio.lowSampleRate == 0 && audio.maxSampleRate == 48000 &&
              audio.compressionQualityModifier == 0.5f);
    }

    scene.files.Remove("Project/TargetProfiles/Windows.json5");
    struct Case {
        const char* text;
        uint32 index;
    };
    const Case rejects[] = {
        {"{\"audioCook\": {\"maxSampleRate\": 7999}}", 1},
        {"{\"audioCook\": {\"highSampleRate\": 192001}}", 2},
        {"{\"audioCook\": {\"mediumSampleRate\": 1}}", 3},
        {"{\"audioCook\": {\"lowSampleRate\": 400000}}", 4},
        {"{\"audioCook\": {\"minSampleRate\": 4000}}", 5},
        {"{\"audioCook\": {\"compressionQualityModifier\": -0.25}}", 6},
        // 프로파일은 JSON5라 NaN·Infinity가 문법을 통과하고 검증의 비유한 판정이 거부한다.
        {"{\"audioCook\": {\"compressionQualityModifier\": NaN}}", 6},
        {"{\"audioCook\": {\"compressionQualityModifier\": Infinity}}", 6},
    };
    for (const Case& item : rejects) {
        REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", item.text));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        auto read = scene.Read("Windows", profile, failure);
        CHECK(!read && read.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSetting &&
              failure.field == TargetProfileField::AudioCook && failure.index == item.index);
    }

    // 경계는 받는다: rate 0·8000·192000, 배수 0.
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5",
                        "{\"audioCook\": {\"maxSampleRate\": 192000, \"minSampleRate\": 8000, "
                        "\"highSampleRate\": 0, \"compressionQualityModifier\": 0}}"));
    TargetProfile profile(scene.allocator);
    TargetProfileFailure failure;
    CHECK(scene.Read("Windows", profile, failure));
}

// 프로젝트 셰이더 설정(Docs/Design/Renderer 32.4절 RS9a2): 기본은 UE 기본(끔), 프로젝트 파일이 칸
// 하나만 덮으면 나머지는 엔진 값이다(struct 병합). 매니페스트 비트는 켬일 때만 bit 0이다.
TEST(TargetProfile_ShaderSettings) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(
        scene.Write("Engine/TargetProfiles/Windows.json5", "{\"materialShaderJobWarning\": 7}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure, false));
        CHECK(!profile.shaderSettings.clearCoatBottomNormal);
        CHECK(profile.shaderSettings.layeredBytesPerPixel == 80);
        CHECK(profile.shaderSettings.layeredClosuresPerPixel == 4);
        CHECK(profile.shaderSettings.allowStaticLighting);
        CHECK(!profile.shaderSettings.rayHitMaterials);
        CHECK(CookedManifestShaderSettingsOf(profile) == 0);
    }

    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderSettings\": {\"clearCoatBottomNormal\": true}}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        CHECK(profile.shaderSettings.clearCoatBottomNormal);
        CHECK(profile.materialShaderJobWarning == 7);
        CHECK(CookedManifestShaderSettingsOf(profile) ==
              CookedManifestShaderSettingClearCoatBottomNormal);
    }

    // Forward+ screen-space 반사(Renderer 34.2절 RS10d)는 bit 2다.
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderSettings\": {\"forwardScreenSpaceReflections\": true}}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        CHECK(profile.shaderSettings.forwardScreenSpaceReflections);
        CHECK(!profile.shaderSettings.clearCoatBottomNormal);
        CHECK(CookedManifestShaderSettingsOf(profile) ==
              CookedManifestShaderSettingForwardScreenSpaceReflections);
    }

    // 정적 조명 끄기(Renderer 30.6.4절 RS7e1)는 bit 3이다(기본이 켬이라 끌 때 켜진다).
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderSettings\": {\"allowStaticLighting\": false}}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        CHECK(!profile.shaderSettings.allowStaticLighting);
        CHECK(CookedManifestShaderSettingsOf(profile) ==
              CookedManifestShaderSettingNoStaticLighting);
    }

    // 히트의 머티리얼 셰이더(RayScene 8.3.4절)는 셰이더 라이브러리의 머리에만 실린다.
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderSettings\": {\"rayHitMaterials\": true}}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        CHECK(profile.shaderSettings.rayHitMaterials);
        CHECK(CookedManifestShaderSettingsOf(profile) == 0);
    }

    // 다층 표면 예산(LayeredSurface 8.4절)은 범위 끝까지 받고 밖은 거부한다.
    struct BudgetCase {
        const char* json;
        bool accepted;
        uint32 index;
    };
    const BudgetCase budgets[] = {
        {"{\"shaderSettings\": {\"layeredBytesPerPixel\": 20, \"layeredClosuresPerPixel\": 8}}",
         true, 0},
        {"{\"shaderSettings\": {\"layeredBytesPerPixel\": 256, \"layeredClosuresPerPixel\": 1}}",
         true, 0},
        {"{\"shaderSettings\": {\"layeredBytesPerPixel\": 19}}", false, 0},
        {"{\"shaderSettings\": {\"layeredBytesPerPixel\": 257}}", false, 0},
        {"{\"shaderSettings\": {\"layeredClosuresPerPixel\": 0}}", false, 1},
        {"{\"shaderSettings\": {\"layeredClosuresPerPixel\": 9}}", false, 1},
    };
    for (const BudgetCase& budget : budgets) {
        REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", budget.json));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        auto read = scene.Read("Windows", profile, failure);
        CHECK(static_cast<bool>(read) == budget.accepted);
        CHECK(budget.accepted || (failure.field == TargetProfileField::LayeredBudget &&
                                  failure.index == budget.index));
    }

    // 모르는 칸은 대입 진단이다(오타가 조용히 끔이 되지 않는다).
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"shaderSettings\": {\"clearCoatNormal\": true}}"));
    TargetProfile profile(scene.allocator);
    TargetProfileFailure failure;
    auto read = scene.Read("Windows", profile, failure);
    CHECK(!read && read.Error() == ErrorCode::InvalidArgument &&
          failure.file == TargetProfileFile::ProjectProfile);
}

// 메시 거리장 설정(Renderer 37.5a절): 기본은 꺼짐이고, 켜면 매니페스트 비트 3이다. 해상도와 밀도는
// 범위 끝까지 받고 밖은 거부한다.
TEST(TargetProfile_MeshDistanceFields) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{}"));
    {
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure, false));
        CHECK(!profile.meshDistanceFields.generate);
        CHECK(profile.meshDistanceFields.maxMeshResolution == 256);
        CHECK(profile.meshDistanceFields.voxelDensity == 0.2f);
        CHECK(CookedManifestShaderSettingsOf(profile) == 0);
    }

    struct Case {
        const char* json;
        bool accepted;
    };
    const Case cases[] = {
        {"{\"meshDistanceFields\": {\"generate\": true}}", true},
        {"{\"meshDistanceFields\": {\"generate\": true, \"maxMeshResolution\": 16, "
         "\"voxelDensity\": 0.001}}",
         true},
        {"{\"meshDistanceFields\": {\"generate\": true, \"maxMeshResolution\": 1024, "
         "\"voxelDensity\": 10}}",
         true},
        {"{\"meshDistanceFields\": {\"maxMeshResolution\": 15}}", false},
        {"{\"meshDistanceFields\": {\"maxMeshResolution\": 1025}}", false},
        {"{\"meshDistanceFields\": {\"voxelDensity\": 0}}", false},
        {"{\"meshDistanceFields\": {\"voxelDensity\": 10.5}}", false},
    };
    for (const Case& item : cases) {
        REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", item.json));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        auto read = scene.Read("Windows", profile, failure);
        CHECK(static_cast<bool>(read) == item.accepted);
        CHECK(item.accepted || failure.field == TargetProfileField::MeshDistanceFields);
        CHECK(!item.accepted || (profile.meshDistanceFields.generate &&
                                 CookedManifestShaderSettingsOf(profile) ==
                                     CookedManifestShaderSettingMeshDistanceFields));
    }
}

// 메시 LOD 그룹(Docs/Design/MeshAnimationAssets 5.8.1절): 기본값, 키별 병합, 대소문자를 가리지 않는
// 찾기, 범위와 이름의 거부.
TEST(TargetProfile_MeshLodGroups) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5",
                        "{\"meshLodGroups\": {\"Small\": {\"lodCount\": 4, \"pixelError\": 10}, "
                        "\"Large\": {\"lodCount\": 2}}}"));
    {
        REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                            "{\"meshLodGroups\": {\"Small\": {\"lodPercentTrianglesScale\": 0.5}, "
                            "\"Crowd\": {\"maxTriangles\": [500, 100]}}}"));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(scene.Read("Windows", profile, failure));
        CHECK(profile.meshLodGroups.Count() == 3);
        const MeshLodGroup* small = FindMeshLodGroup(profile, "SMALL");
        REQUIRE(small != nullptr);
        CHECK(small->lodCount == 4 && small->pixelError == 10.0f &&
              small->lodPercentTrianglesScale == 0.5f && small->basePercentTrianglesScale == 1.0f);
        const MeshLodGroup* crowd = FindMeshLodGroup(profile, "Crowd");
        REQUIRE(crowd != nullptr && crowd->maxTriangles.Size() == 2);
        CHECK(crowd->maxTriangles[1] == 100 && crowd->maxVertices.IsEmpty());
        CHECK(crowd->lodCount == 1 && crowd->streamedLods == 0 && !crowd->supportLodStreaming &&
              crowd->lightMapResolution == 64 && crowd->hardAngleThreshold == 80.0f);
        CHECK(FindMeshLodGroup(profile, "Medium") == nullptr);
        CHECK(FindMeshLodGroup(profile, "") == nullptr);
    }

    struct Case {
        const char* group;
        bool accepted;
    };
    const Case cases[] = {
        {"\"lodCount\": 8, \"streamedLods\": 8, \"lightMapResolution\": 4096", true},
        {"\"lodCount\": 0", false},
        {"\"lodCount\": 9", false},
        {"\"streamedLods\": 9", false},
        {"\"lightMapResolution\": 0", true},
        {"\"lightMapResolution\": -1", false},
        {"\"lightMapResolution\": 4097", false},
        {"\"basePercentTriangles\": 0, \"basePercentVertices\": 1", true},
        {"\"basePercentTriangles\": 1.5", false},
        {"\"basePercentVertices\": -0.5", false},
        {"\"lodPercentTriangles\": 50", false},
        {"\"lodPercentVertices\": 50", false},
        {"\"maxTriangles\": [2], \"maxVertices\": [4]", true},
        {"\"maxTriangles\": [8, 1]", false},
        {"\"maxVertices\": [3]", false},
        {"\"maxVertices\": [9, 9, 9, 9, 9, 9, 9, 9, 9]", false},
        {"\"maxDeviation\": 1000.5", false},
        {"\"pixelError\": 0.5", false},
        {"\"weldingThreshold\": 10.5", false},
        {"\"hardAngleThreshold\": 180.5", false},
        {"\"basePercentTrianglesScale\": 2", false},
        {"\"basePercentVerticesScale\": -1", false},
        {"\"lodPercentTrianglesScale\": 2", false},
        {"\"lodPercentVerticesScale\": 2", false},
        {"\"maxDeviationBias\": -1000, \"pixelErrorBias\": -1000, "
         "\"weldingThresholdBias\": -10, \"hardAngleThresholdBias\": -180",
         true},
        {"\"maxDeviationBias\": -1001", false},
        {"\"pixelErrorBias\": 1001", false},
        {"\"weldingThresholdBias\": 11", false},
        {"\"hardAngleThresholdBias\": 181", false},
        {"\"silhouetteImportanceBias\": -5, \"textureImportanceBias\": 5", true},
        {"\"silhouetteImportanceBias\": -6", false},
        {"\"textureImportanceBias\": 6", false},
        {"\"shadingImportanceBias\": 6", false},
    };
    for (const Case& item : cases) {
        String json(scene.allocator);
        REQUIRE(json.TryAppend("{\"meshLodGroups\": {\"Edited\": {") &&
                json.TryAppend(item.group) && json.TryAppend("}}}") &&
                json.TryAppend(StringView("\0", 1)));
        REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", json.View().Data()));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        auto read = scene.Read("Windows", profile, failure);
        CHECK(static_cast<bool>(read) == item.accepted);
        // 엔진의 두 그룹 뒤다.
        CHECK(item.accepted ||
              (failure.field == TargetProfileField::MeshLodGroup && failure.index == 2 &&
               failure.code == AssetDiagnosticCode::InvalidSetting));
    }

    // 이름이 없거나, 앞의 이름과 대소문자만 다르다.
    const char* names[] = {"", "None", "SMALL"};
    for (const char* name : names) {
        String json(scene.allocator);
        REQUIRE(json.TryAppend("{\"meshLodGroups\": {\"") && json.TryAppend(name) &&
                json.TryAppend("\": {}}}") && json.TryAppend(StringView("\0", 1)));
        REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", json.View().Data()));
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        CHECK(!scene.Read("Windows", profile, failure) &&
              failure.field == TargetProfileField::MeshLodGroup && failure.index == 2);
    }
}

// Polyte 쿠킹은 필드의 기본이 꺼짐이고, 엔진이나 프로젝트의 프로파일이 켜고
// 끈다(Docs/Design/Polyte 3.1절).
TEST(TargetProfile_Polyte) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{}"));
    TargetProfile engine(scene.allocator);
    TargetProfileFailure failure;
    REQUIRE(scene.Read("Windows", engine, failure, false));
    CHECK(!engine.polyte);
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", "{\"polyte\": true}"));
    TargetProfile project(scene.allocator);
    REQUIRE(scene.Read("Windows", project, failure));
    CHECK(project.polyte);
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{\"polyte\": true}"));
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5", "{\"polyte\": false}"));
    TargetProfile disabled(scene.allocator);
    REQUIRE(scene.Read("Windows", disabled, failure));
    CHECK(!disabled.polyte);
}

// Control Rig의 디버그 노드는 기본으로 남고, 엔진이나 프로젝트의 프로파일이 뺀다(Docs/Design/
// ControlRig 9.11절).
TEST(TargetProfile_ControlRigDebugNodes) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{}"));
    TargetProfile engine(scene.allocator);
    TargetProfileFailure failure;
    REQUIRE(scene.Read("Windows", engine, failure, false));
    CHECK(engine.controlRigDebugNodes);
    REQUIRE(
        scene.Write("Project/TargetProfiles/Windows.json5", "{\"controlRigDebugNodes\": false}"));
    TargetProfile project(scene.allocator);
    REQUIRE(scene.Read("Windows", project, failure));
    CHECK(!project.controlRigDebugNodes);
    REQUIRE(
        scene.Write("Engine/TargetProfiles/Windows.json5", "{\"controlRigDebugNodes\": false}"));
    REQUIRE(
        scene.Write("Project/TargetProfiles/Windows.json5", "{\"controlRigDebugNodes\": true}"));
    TargetProfile restored(scene.allocator);
    REQUIRE(scene.Read("Windows", restored, failure));
    CHECK(restored.controlRigDebugNodes);
}

// Plume static 거짓 렌더러 빼기는 기본으로 켜져 있고, 프로젝트 프로파일이 끈다(Docs/Design/Plume/
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4절).
TEST(TargetProfile_PlumeCookOutStaticDisabledRenderers) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "{}"));
    TargetProfile engine(scene.allocator);
    TargetProfileFailure failure;
    REQUIRE(scene.Read("Windows", engine, failure, false));
    CHECK(engine.plumeCookOutStaticDisabledRenderers);
    REQUIRE(scene.Write("Project/TargetProfiles/Windows.json5",
                        "{\"plumeCookOutStaticDisabledRenderers\": false}"));
    TargetProfile project(scene.allocator);
    REQUIRE(scene.Read("Windows", project, failure));
    CHECK(!project.plumeCookOutStaticDisabledRenderers);
}

// 설정 JSON 층 도우미: 없는 파일(existed false·성공), 크기 상한(File·CapacityExceeded), JSON
// 문법(Json·위치), 대입 진단(Text), 성공(existed true).
TEST(TargetProfile_ConfigJsonLayer) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    auto lease = scene.types.AcquireValueType(GeneratedType<TargetProfile>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    TargetProfile profile(scene.allocator);
    const auto target = reflection_text::AssignmentTarget::Value(
        scene.objects, scene.objects.OwnerAccess(), lease.Value(), &profile, scene.allocator);
    TextDiagnostics diagnostics(scene.allocator);
    ConfigJsonOutcome outcome;
    REQUIRE(ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/none.json", target,
                                diagnostics, outcome));
    CHECK(!outcome.existed && outcome.stage == ConfigJsonStage::None);

    Array<uint8> large(scene.allocator);
    REQUIRE(large.TryResize(ConfigJsonMaxFileBytes + 1));
    memset(large.Data(), ' ', large.Size());
    large[0] = '{';
    large[large.Size() - 1] = '}';
    REQUIRE(scene.files.AddFile("large.json", large.View()));
    auto tooLarge = ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/large.json", target,
                                        diagnostics, outcome);
    CHECK(!tooLarge && tooLarge.Error() == ErrorCode::CapacityExceeded &&
          outcome.stage == ConfigJsonStage::File);

    REQUIRE(scene.Write("broken.json", "{\n  \"bulkAlignment\": ]\n}"));
    auto broken = ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/broken.json", target,
                                      diagnostics, outcome);
    CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument &&
          outcome.stage == ConfigJsonStage::Json && outcome.line == 2 && outcome.column > 0);

    REQUIRE(scene.Write("unknown.json", "{\"bulkAlignmentX\": 1}"));
    auto unknown = ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/unknown.json",
                                       target, diagnostics, outcome);
    CHECK(!unknown && outcome.stage == ConfigJsonStage::Text && diagnostics.HasErrors());

    REQUIRE(scene.Write("good.json", "{\"bulkAlignment\": 8}"));
    REQUIRE(ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/good.json", target,
                                diagnostics, outcome));
    CHECK(outcome.existed && profile.bulkAlignment == 8);

    // 사람이 고치는 설정 파일이라 JSON5로 읽는다(주석·따옴표 없는 키·끝 쉼표 — ConfigSystem 4.1절).
    REQUIRE(scene.Write("json5.json5", "// profile\n{ bulkAlignment: 16, /* tail */ }"));
    REQUIRE(ApplyConfigJsonFile(scene.allocator, scene.files, "profiles/json5.json5", target,
                                diagnostics, outcome));
    CHECK(outcome.existed && profile.bulkAlignment == 16);
}

// 호스트 프로파일: 재정의 이름을 따르고, 비면 HostPlatformName()이다. 엔진 파일이 없는 플랫폼은
// 엔진 파일 없음(InvalidSetting).
TEST(TargetProfile_HostProfile) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    const char* names[] = {"Windows", "Mac", "Android", "IOS"};
    for (const char* name : names) {
        String path(scene.allocator);
        REQUIRE(path.TryAppend("Engine/TargetProfiles/") && path.TryAppend(name) &&
                path.TryAppend(".json5"));
        REQUIRE(scene.Write(path.View(), "{}"));
    }

    TextDiagnostics diagnostics(scene.allocator);
    TargetProfile profile(scene.allocator);
    TargetProfileFailure failure;
    REQUIRE(ReadHostTargetProfile(scene.Context(), "", profile, diagnostics, &failure));
    CHECK(profile.id.View() == HostPlatformName());
    REQUIRE(ReadHostTargetProfile(scene.Context(), "Android", profile, diagnostics, &failure));
    CHECK(profile.id.View() == "Android");
    auto missing = ReadHostTargetProfile(scene.Context(), "Linux", profile, diagnostics, &failure);
    CHECK(!missing && failure.code == AssetDiagnosticCode::InvalidSetting &&
          failure.file == TargetProfileFile::EngineProfile);
}

// 엔진 파일 셋(저장소 Engine/Config — 10.3절 1항 값, LOD 그룹 27행, norm16은 Android만 false).
TEST(TargetProfile_EngineFiles) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    String engineConfig = EngineConfigFromSource(scene.allocator);
    TargetProfileContext real = scene.Context(false);
    real.files = &platform::PhysicalFileSystem();
    real.engineConfigDirectory = engineConfig.View();
    struct Expected {
        const char* id;
        Span<const StringView> backends;
        Span<const StringView> formats;
        bool norm16;
    };
    const StringView windowsBackends[] = {"D3D12", "D3D11", "Vulkan"};
    const StringView windowsFormats[] = {"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5"};
    const StringView androidBackends[] = {"OpenGL"};
    const StringView androidFormats[] = {"GLES31_ANDROID"};
    const StringView macBackends[] = {"Metal"};
    const StringView macFormats[] = {"METAL_SM5"};
    const StringView iosFormats[] = {"METAL_IOS"};
    const StringView iosSimulatorFormats[] = {"METAL_IOS_SIM"};
    const Expected rows[] = {{"Windows", windowsBackends, windowsFormats, true},
                             {"Android", androidBackends, androidFormats, false},
                             {"Mac", macBackends, macFormats, true},
                             {"IOS", macBackends, iosFormats, true},
                             {"IOSSimulator", macBackends, iosSimulatorFormats, true}};
    for (const Expected& row : rows) {
        TextDiagnostics diagnostics(scene.allocator);
        TargetProfile profile(scene.allocator);
        TargetProfileFailure failure;
        REQUIRE(ReadTargetProfile(real, row.id, profile, diagnostics, &failure));
        REQUIRE(profile.graphicsBackends.Size() == row.backends.Size());
        for (usize index = 0; index < row.backends.Size(); ++index) {
            CHECK(profile.graphicsBackends[index].View() == row.backends[index]);
            const ShaderFormatList* list = profile.shaderFormats.Find(row.backends[index]);
            REQUIRE(list != nullptr && list->formats.Size() == 1);
            CHECK(list->formats[0].View() == row.formats[index]);
        }

        CHECK(profile.textureLodGroups.Count() == 27 &&
              profile.textureNorm16Supported == row.norm16);

        // 메시 LOD 그룹은 플랫폼마다 같은 일곱이다(UE BaseEngine.ini [StaticMeshLODSettings]).
        CHECK(profile.meshLodGroups.Count() == 7);
        const MeshLodGroup* level = FindMeshLodGroup(profile, "levelarchitecture");
        REQUIRE(level != nullptr);
        CHECK(level->lodCount == 4 && level->lightMapResolution == 32 &&
              level->lodPercentTriangles == 0.5f && level->pixelError == 12.0f &&
              level->silhouetteImportance == MeshLodGroupImportance::High);
        const MeshLodGroup* foliage = FindMeshLodGroup(profile, "Foliage");
        REQUIRE(foliage != nullptr);
        CHECK(foliage->lodCount == 1 && foliage->lightMapResolution == 64 &&
              foliage->displayName.View() == "Foliage");

        // 매니페스트 backend 표(10.3.1절 A4f2 8번): 프로필 순서 그대로이고 매니페스트 검증을
        // 통과한다.
        CookedManifest manifest(scene.allocator);
        REQUIRE(manifest.profileId.TryAssign(row.id));
        REQUIRE(MakeCookedManifestBackends(scene.allocator, profile, manifest.backends));
        REQUIRE(manifest.backends.Size() == row.backends.Size());
        for (usize index = 0; index < row.backends.Size(); ++index) {
            CHECK(manifest.backends[index].name.View() == row.backends[index] &&
                  manifest.backends[index].formats.Size() == 1 &&
                  manifest.backends[index].formats[0].View() == row.formats[index]);
        }

        CHECK(ValidateCookedManifest(manifest, scene.allocator));
    }
}

// MakeCookedManifestBackends(10.3.1절 A4f2 8번): 형식 여럿의 순서를 지키고, 셰이더 없는 프로필은 빈
// 표이며, 호출 전 out 내용은 지운다. 검증하지 않은 프로필(형식 목록 없는 backend)은
// InvalidArgument다. 할당 실패(모든 지점)는 그 오류다.
TEST(TargetProfile_ManifestBackends) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    Allocator& allocator = scene.allocator;
    TargetProfile profile(allocator);
    REQUIRE(profile.graphicsBackends.TryEmplaceBack(allocator));
    REQUIRE(profile.graphicsBackends[0].TryAssign("Vulkan"));
    REQUIRE(profile.graphicsBackends.TryEmplaceBack(allocator));
    REQUIRE(profile.graphicsBackends[1].TryAssign("D3D12"));
    auto addFormats = [&](StringView backend, StringView first, StringView second) {
        String key(allocator);
        ShaderFormatList list(allocator);
        return key.TryAssign(backend).IsOk() && list.formats.TryEmplaceBack(allocator).IsOk() &&
               list.formats[0].TryAssign(first).IsOk() &&
               (second.IsEmpty() || (list.formats.TryEmplaceBack(allocator).IsOk() &&
                                     list.formats[1].TryAssign(second).IsOk())) &&
               profile.shaderFormats.Insert(Move(key), Move(list)).IsOk();
    };
    // Map 순서(D3D12 먼저)와 무관하게 graphicsBackends 순서(Vulkan 먼저)다.
    REQUIRE(addFormats("D3D12", "D3D12_SM6", "D3D12_SM5"));
    REQUIRE(addFormats("Vulkan", "VULKAN_SM5", StringView()));
    Array<CookedManifestBackend> out(allocator);
    REQUIRE(out.TryEmplaceBack(allocator));
    REQUIRE(MakeCookedManifestBackends(allocator, profile, out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].name.View() == "Vulkan" && out[0].formats.Size() == 1 &&
          out[1].name.View() == "D3D12" && out[1].formats.Size() == 2 &&
          out[1].formats[0].View() == "D3D12_SM6" && out[1].formats[1].View() == "D3D12_SM5");

    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        Array<CookedManifestBackend> table(failing);
        auto made = MakeCookedManifestBackends(failing, profile, table);
        if (failing.Attempts() < attempt) {
            REQUIRE(made);
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    failing.DisableFailure();
    CHECK(failures > 0);

    TargetProfile shaderless(allocator);
    REQUIRE(MakeCookedManifestBackends(allocator, shaderless, out));
    CHECK(out.IsEmpty());

    // 미리보기 backend는 출시 backend 뒤에 preview 표시로 온다(Renderer 31.10절 RS8c2).
    REQUIRE(profile.previewGraphicsBackends.TryEmplaceBack(allocator));
    REQUIRE(profile.previewGraphicsBackends[0].TryAssign("OpenGL"));
    REQUIRE(addFormats("OpenGL", "GLES31_PC", StringView()));
    REQUIRE(MakeCookedManifestBackends(allocator, profile, out));
    REQUIRE(out.Size() == 3);
    CHECK(!out[0].preview && !out[1].preview && out[2].preview && out[2].name.View() == "OpenGL" &&
          out[2].formats[0].View() == "GLES31_PC");
    CHECK(ShaderCookBackendCount(profile) == 3 &&
          ShaderCookBackendAt(profile, 1).View() == "D3D12" &&
          ShaderCookBackendAt(profile, 2).View() == "OpenGL");
    CHECK(TargetProfileServesBackend(profile, "OpenGL") &&
          TargetProfileServesBackend(profile, "Vulkan") &&
          !TargetProfileServesBackend(profile, "Metal"));
    profile.previewGraphicsBackends.Clear();
    CHECK(!TargetProfileServesBackend(profile, "OpenGL"));

    REQUIRE(profile.graphicsBackends.TryEmplaceBack(allocator));
    REQUIRE(profile.graphicsBackends[2].TryAssign("Metal"));
    CHECK(MakeCookedManifestBackends(allocator, profile, out).Error() ==
          ErrorCode::InvalidArgument);
}

// 프로파일 id 목록(RocksStrata 29장 ST6d8): 엔진 폴더의 `<id>.json5` 파일 이름만 byte 순서로 둔다.
// 내용은 읽지 않고, 프로젝트 폴더는 보지 않는다. 실패하면 목록이 빈다.
TEST(TargetProfile_ListProfileIds) {
    ProfileScene scene;
    REQUIRE(scene.Ready());
    Array<String> ids(scene.allocator);
    const auto list = [&]() noexcept {
        return ListTargetProfileIds(scene.files, EngineDirectory, ids);
    };
    // 폴더가 없으면 NotFound이고 앞의 목록을 남기지 않는다.
    REQUIRE(ids.TryEmplaceBack(scene.allocator));
    CHECK(list().Error() == ErrorCode::NotFound);
    CHECK(ids.IsEmpty());

    REQUIRE(scene.files.AddDirectory("Engine/TargetProfiles"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Windows.json5", "not json"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Android.json5", "{}"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Mac.json5", "{}"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Notes.txt", "{}"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Old.json", "{}"));
    REQUIRE(scene.Write("Engine/TargetProfiles/.json5", "{}"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Bad Name.json5", "{}"));
    REQUIRE(scene.files.AddDirectory("Engine/TargetProfiles/Folder.json5"));
    REQUIRE(scene.Write("Engine/TargetProfiles/Nested/Inner.json5", "{}"));
    REQUIRE(scene.Write("Project/TargetProfiles/Extra.json5", "{}"));
    REQUIRE(list());
    REQUIRE(ids.Size() == 3);
    CHECK(ids[0].View() == "Android" && ids[1].View() == "Mac" && ids[2].View() == "Windows");

    // 할당 실패는 어느 단계든 OutOfMemory이고 목록이 빈다.
    test::NFailAllocator failing(scene.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        Array<String> partial(failing);
        auto listed = ListTargetProfileIds(scene.files, EngineDirectory, partial);
        if (failing.Attempts() < attempt) {
            REQUIRE(listed);
            CHECK(partial.Size() == 3);
            break;
        }

        CHECK(listed.Error() == ErrorCode::OutOfMemory);
        CHECK(partial.IsEmpty());
        ++failures;
    }

    failing.DisableFailure();
    CHECK(failures > 0);

    // 훑기 실패는 파일 시스템 오류 그대로다.
    scene.files.Remove("Engine/TargetProfiles");
    REQUIRE(scene.files.AddDirectory("Engine/TargetProfiles", false,
                                     asset_database_test::MemoryFault::Enumerate));
    const auto failed = list();
    CHECK(!failed && failed.Error() != ErrorCode::NotFound);
    CHECK(ids.IsEmpty());

    // 저장소의 엔진 설정이다.
    const String config = EngineConfigFromSource(scene.allocator);
    REQUIRE(ListTargetProfileIds(platform::PhysicalFileSystem(), config.View(), ids));
    bool windows = false;
    for (usize index = 0; index < ids.Size(); ++index) {
        windows = windows || ids[index].View() == "Windows";
        CHECK(index == 0 || StringView::CompareBytes(ids[index - 1].View(), ids[index].View()) < 0);
    }

    CHECK(windows);
}

} // namespace target_profile_tests_file
