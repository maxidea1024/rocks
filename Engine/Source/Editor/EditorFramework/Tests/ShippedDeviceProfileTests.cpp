#include <Config/DeviceProfileSettings.generated.h>
#include <Config/DeviceProfiles.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <HostConfig/EngineFiles.h>
#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

// 배포하는 기기 프로필이 렌더러 설정에 주는 값의 시험이다. 엔진 폴더의 파일(HostConfig)과 렌더러
// 설정을 함께 볼 수 있는 모듈이라 여기에 둔다.
using namespace rocks;
namespace shipped_device_profile_tests_file {

// 배포하는 Engine/Config/DeviceProfiles.json5가 시스템 메모리 크기로 텍스처 그룹의 메모리 등급을
// 고르는지 본다(TextureStreaming 5.10.2절). 경계는 8 GiB와 6 GiB다.
TEST(EditorFramework_ShippedDeviceProfilesTextureGroupMemoryTier) {
    struct Bucket {
        double memoryMiB;
        uint32 memoryTier;
    };

    constexpr uint64 MaxProfileBytes = 1024 * 1024;
    constexpr Bucket Buckets[] = {{16384.0, 0}, {8192.0, 0}, {8191.0, 1},
                                  {6144.0, 1},  {6143.0, 2}, {1024.0, 2}};
    constexpr StringView Platforms[] = {"Windows", "Mac", "Android"};
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(ReadEngineFile("Config/DeviceProfiles.json5", MaxProfileBytes, bytes));
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    for (const StringView platform : Platforms) {
        for (const Bucket& bucket : Buckets) {
            config::ConfigContextOptions options;
            options.mode = config::ConfigMode::Standard;
            options.platform = platform;
            test::config::ConfigFixture settings(test::config::DevelopmentRules(options));
            config::ConfigContext& context = settings.Context();
            REQUIRE(config::RegisterDeviceProfileSettings(context));
            REQUIRE(render::RegisterRendererSettings(context));
            REQUIRE(context.AddLayerText(config::ConfigLayer::Engine, "DeviceProfiles.json5",
                                         "DeviceProfiles", "Engine/Config/DeviceProfiles.json5",
                                         text));
            REQUIRE(context.Sync());
            config::DeviceTraits traits(allocator);
            REQUIRE(traits.SetText(config::DeviceTraitNames::Platform, platform));
            REQUIRE(traits.SetNumber(config::DeviceTraitNames::SystemMemoryMiB, bucket.memoryMiB));
            config::DeviceProfileSelection selected(allocator);
            REQUIRE(config::ApplyDeviceProfile(context, {}, traits, selected));
            REQUIRE(context.Sync());
            REQUIRE(context.CompleteStartup());
            CHECK(selected.profile.View() == platform);
            const render::TextureStreamingSettings streaming =
                render::TextureStreamingSettingsFromCVars();
            CHECK(streaming.groupMemoryTier == bucket.memoryTier);
            CHECK(streaming.groupQualityLevel == -1 && streaming.groupMaxQualityLevel == -1);
        }
    }
}

} // namespace shipped_device_profile_tests_file
