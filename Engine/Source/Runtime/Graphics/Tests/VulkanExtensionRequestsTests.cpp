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

// 기능 사슬 마디 흉내다(sType·pNext 자리 — 시험은 Vulkan 헤더를 들이지 않는다).
struct FakeFeature {
    uint32 tag = 0;
    void* next = nullptr;
};

// 자기 마디를 사슬 머리 앞에 붙이는 provider다(XeSS xessVKGetRequiredDeviceFeatures 꼴).
class ChainProvider final : public VulkanExtensionProvider {
public:
    FakeFeature node;
    // 이 provider가 내는 device 확장 이름이다(null이면 없음).
    const char* extension = nullptr;
    void* seenInstance = nullptr;
    void* seenPhysical = nullptr;

    uint32 InstanceExtensions(Span<const char*> out) noexcept override {
        (void)out;
        return 0;
    }

    uint32 DeviceExtensions(void* instance, void* physicalDevice,
                            Span<const char*> out) noexcept override {
        (void)instance;
        (void)physicalDevice;
        if (extension == nullptr || out.IsEmpty()) {
            return 0;
        }

        out[0] = extension;
        return 1;
    }

    void PatchDeviceFeatures(void* instance, void* physicalDevice,
                             void** features) noexcept override {
        seenInstance = instance;
        seenPhysical = physicalDevice;
        node.next = *features;
        *features = &node;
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

// 사슬 고치기는 넣은 순서대로 handle을 넘기고, 기본 provider는 사슬을 바꾸지 않는다(Renderer
// 50.8절 UP4a).
TEST(VulkanExtensionRequests_PatchDeviceFeaturesKeepsOrder) {
    VulkanExtensionRequests requests;
    FixedProvider plain;
    ChainProvider first;
    first.node.tag = 1;
    ChainProvider second;
    second.node.tag = 2;
    FakeFeature head;
    void* chain = &head;
    int instanceToken = 0;
    int physicalToken = 0;
    CHECK(requests.PatchDeviceFeatures(&instanceToken, &physicalToken, {}, &chain) == 0);
    CHECK(chain == &head);

    CHECK(requests.Add(plain));
    CHECK(requests.PatchDeviceFeatures(&instanceToken, &physicalToken, {}, &chain) == 0);
    CHECK(chain == &head);

    CHECK(requests.Add(first));
    CHECK(requests.Add(second));
    CHECK(requests.PatchDeviceFeatures(&instanceToken, &physicalToken, {}, &chain) == 0);
    // second가 나중에 붙어 머리다: second → first → head.
    CHECK(chain == &second.node);
    CHECK(second.node.next == &first.node);
    CHECK(first.node.next == &head);
    CHECK(first.seenInstance == &instanceToken && first.seenPhysical == &physicalToken);
    CHECK(second.seenInstance == &instanceToken && second.seenPhysical == &physicalToken);
}

// 자기 device 확장이 켜지지 않은 provider는 사슬을 고치지 않고 건너뛴 수로 센다(RenderBase 개정
// 92 — 켜지 않은 확장의 기능 구조 금지).
TEST(VulkanExtensionRequests_PatchDeviceFeaturesSkipsProviderWithoutExtensions) {
    VulkanExtensionRequests requests;
    ChainProvider enabledProvider;
    enabledProvider.node.tag = 1;
    enabledProvider.extension = "VK_TEST_enabled";
    ChainProvider missingProvider;
    missingProvider.node.tag = 2;
    missingProvider.extension = "VK_TEST_missing";
    CHECK(requests.Add(enabledProvider));
    CHECK(requests.Add(missingProvider));
    FakeFeature head;
    void* chain = &head;
    const char* enabled[2] = {"VK_KHR_swapchain", "VK_TEST_enabled"};
    const uint32 skipped =
        requests.PatchDeviceFeatures(nullptr, nullptr, Span<const char* const>(enabled, 2), &chain);
    CHECK(skipped == 1);
    CHECK(chain == &enabledProvider.node);
    CHECK(enabledProvider.node.next == &head);
    CHECK(missingProvider.node.next == nullptr);
}
} // namespace vulkan_extension_requests_tests_file
