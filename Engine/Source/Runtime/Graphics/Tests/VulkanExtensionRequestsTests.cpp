#include <Core/Text/StringView.h>
#include <Graphics/VulkanExtensionRequests.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace vulkan_extension_requests_tests_file {

using namespace rocks::graphics;

namespace {

// 고정 이름 목록을 내는 provider다. claimed가 참이면 남은 칸보다 큰 수를 돌려준다(잘못된 provider).
class FixedProvider final : public VulkanExtensionProvider {
public:
    const char* instanceNames[4] = {};
    uint32 instanceCount = 0;
    const char* deviceNames[4] = {};
    uint32 deviceCount = 0;
    void* seenInstance = nullptr;
    void* seenPhysical = nullptr;
    bool overclaim = false;

    uint32 InstanceExtensions(Span<const char*> out) noexcept override {
        return Fill(instanceNames, instanceCount, out);
    }

    uint32 DeviceExtensions(void* instance, void* physicalDevice,
                            Span<const char*> out) noexcept override {
        seenInstance = instance;
        seenPhysical = physicalDevice;
        return Fill(deviceNames, deviceCount, out);
    }

private:
    uint32 Fill(const char* const* names, uint32 count, Span<const char*> out) const noexcept {
        uint32 written = 0;
        for (; written < count && written < out.Size(); ++written) {
            out[written] = names[written];
        }

        return overclaim ? count + 8 : written;
    }
};

bool Same(const char* left, const char* right) noexcept {
    return StringView(left) == StringView(right);
}

} // namespace

TEST(VulkanExtensionRequests_AddRemoveAndErrors) {
    VulkanExtensionRequests requests;
    FixedProvider providers[MaxVulkanExtensionProviders + 1];
    CHECK(requests.ProviderCount() == 0);
    for (uint32 index = 0; index < MaxVulkanExtensionProviders; ++index) {
        CHECK(requests.Add(providers[index]));
    }

    CHECK(requests.ProviderCount() == MaxVulkanExtensionProviders);
    CHECK(requests.Add(providers[0]).Error() == ErrorCode::AlreadyRegistered);
    CHECK(requests.Add(providers[MaxVulkanExtensionProviders]).Error() ==
          ErrorCode::CapacityExceeded);
    requests.Remove(providers[3]);
    CHECK(requests.ProviderCount() == MaxVulkanExtensionProviders - 1);
    // 없는 provider를 빼도 아무것도 바뀌지 않는다.
    requests.Remove(providers[3]);
    CHECK(requests.ProviderCount() == MaxVulkanExtensionProviders - 1);
    CHECK(requests.Add(providers[MaxVulkanExtensionProviders]));
    CHECK(requests.ProviderCount() == MaxVulkanExtensionProviders);
}

TEST(VulkanExtensionRequests_CollectKeepsOrderAndPassesHandles) {
    VulkanExtensionRequests requests;
    FixedProvider first;
    first.instanceNames[0] = "VK_A";
    first.instanceCount = 1;
    first.deviceNames[0] = "VK_D1";
    first.deviceNames[1] = "VK_D2";
    first.deviceCount = 2;
    FixedProvider second;
    second.instanceNames[0] = "VK_B";
    second.instanceNames[1] = "VK_C";
    second.instanceCount = 2;
    second.deviceNames[0] = "VK_D3";
    second.deviceCount = 1;
    CHECK(requests.Add(first));
    CHECK(requests.Add(second));

    const char* names[8] = {};
    CHECK(requests.CollectInstance(Span<const char*>(names)) == 3);
    CHECK(Same(names[0], "VK_A") && Same(names[1], "VK_B") && Same(names[2], "VK_C"));

    int instanceToken = 0;
    int physicalToken = 0;
    CHECK(requests.CollectDevice(&instanceToken, &physicalToken, Span<const char*>(names)) == 3);
    CHECK(Same(names[0], "VK_D1") && Same(names[1], "VK_D2") && Same(names[2], "VK_D3"));
    CHECK(first.seenInstance == &instanceToken && first.seenPhysical == &physicalToken);
    CHECK(second.seenInstance == &instanceToken && second.seenPhysical == &physicalToken);

    // 빼면 남은 provider 순서가 유지된다.
    requests.Remove(first);
    CHECK(requests.CollectInstance(Span<const char*>(names)) == 2);
    CHECK(Same(names[0], "VK_B") && Same(names[1], "VK_C"));
}

TEST(VulkanExtensionRequests_CollectTruncatesToOutput) {
    VulkanExtensionRequests requests;
    FixedProvider first;
    first.instanceNames[0] = "VK_A";
    first.instanceNames[1] = "VK_B";
    first.instanceCount = 2;
    FixedProvider second;
    second.instanceNames[0] = "VK_C";
    second.instanceCount = 1;
    CHECK(requests.Add(first));
    CHECK(requests.Add(second));

    const char* names[2] = {};
    CHECK(requests.CollectInstance(Span<const char*>(names)) == 2);
    CHECK(Same(names[0], "VK_A") && Same(names[1], "VK_B"));

    // 남은 칸보다 큰 수를 돌려주는 provider도 칸 수까지만 센다(채우지 않은 칸은 null로 남고 장치
    // 생성이 건너뛴다).
    first.overclaim = true;
    const char* wide[3] = {};
    CHECK(requests.CollectInstance(Span<const char*>(wide)) == 3);
    CHECK(Same(wide[0], "VK_A") && Same(wide[1], "VK_B") && wide[2] == nullptr);
    const char* narrow[1] = {};
    CHECK(requests.CollectInstance(Span<const char*>(narrow)) == 1);
    CHECK(requests.CollectInstance(Span<const char*>()) == 0);
}
} // namespace vulkan_extension_requests_tests_file
