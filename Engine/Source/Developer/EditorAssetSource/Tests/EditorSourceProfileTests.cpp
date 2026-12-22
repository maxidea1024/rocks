#include <AssetRuntime/CookedManifest.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorAssetSource/EditorSourceProfile.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 원천 프로필 시험이다(Docs/Design/AssetSystem 22.4절 5 "SP-AS6 연결"·"AS5d 세부", EPS11): 장치가
// graphics backend면 그 하나로 줄임, 미리보기 backend면 graphics는 그대로·미리보기만 그 장치(빠진
// 미리보기 형식 칸 지움), 렌더 경로 전체, 나머지 칸 복사, 결과가 매니페스트 backend 표를 만듦, 오류
// (목록에 없는 장치·빈 형식·상한 초과·문법·목록 안 중복·남는 graphics 형식과 중복)와 out 무변화,
// 할당 실패.
using namespace rocks;

namespace editor_source_profile_tests_file {

struct HostProfile {
    explicit HostProfile(Allocator& allocator) noexcept : profile(allocator), settings(allocator) {
        ready = Fill(allocator);
    }

    static bool AddName(Allocator& allocator, Array<String>& names, StringView name) noexcept {
        String copy(allocator);
        return copy.TryAssign(name) && names.TryPushBack(Move(copy));
    }

    bool AddFormats(Allocator& allocator, StringView backend, StringView format) noexcept {
        String key(allocator);
        ShaderFormatList list(allocator);
        return key.TryAssign(backend) && AddName(allocator, list.formats, format) &&
               profile.shaderFormats.Insert(Move(key), Move(list));
    }

    bool Fill(Allocator& allocator) noexcept {
        TextureLodGroup group;
        group.maxLodSize = 512;
        profile.bulkAlignment = 8192;
        settings.cookSoftReferences = true;
        return profile.id.TryAssign("Windows") &&
               AddName(allocator, profile.graphicsBackends, "D3D12") &&
               AddName(allocator, profile.graphicsBackends, "Vulkan") &&
               AddName(allocator, profile.previewGraphicsBackends, "OpenGL") &&
               AddName(allocator, profile.previewGraphicsBackends, "Metal") &&
               AddFormats(allocator, "D3D12", "SM6") && AddFormats(allocator, "Vulkan", "VK_SM6") &&
               AddFormats(allocator, "OpenGL", "GLES31_PC") &&
               AddFormats(allocator, "Metal", "METAL_SM5") &&
               profile.textureLodGroups.Insert(TextureGroup::World, group) &&
               AddName(allocator, settings.neverCook, "/Game/Never/") &&
               AddName(allocator, settings.renderPaths, "ForwardPlus");
    }

    TargetProfile profile;
    CookSettings settings;
    bool ready = false;
};

bool NamesAre(const Array<String>& names, Span<const StringView> expected) noexcept {
    if (names.Size() != expected.Size()) {
        return false;
    }

    for (usize at = 0; at < names.Size(); ++at) {
        if (names[at].View() != expected[at]) {
            return false;
        }
    }

    return true;
}

bool FormatsAre(const TargetProfile& profile, StringView backend,
                Span<const StringView> expected) noexcept {
    const ShaderFormatList* list = profile.shaderFormats.Find(backend);
    return list != nullptr && NamesAre(list->formats, expected);
}

TEST(EditorSourceProfile_ShippedDevice) {
    SystemAllocator allocator;
    HostProfile host(allocator);
    REQUIRE(host.ready);
    TargetProfile profile(allocator);
    CookSettings settings(allocator);
    const StringView formats[] = {"VK_SM6", "VK_SM5"};
    REQUIRE(
        MakeEditorSourceProfile(host.profile, host.settings, "Vulkan", formats, profile, settings));
    const StringView backends[] = {"Vulkan"};
    CHECK(profile.id.View() == "Windows");
    CHECK(NamesAre(profile.graphicsBackends, backends));
    CHECK(profile.previewGraphicsBackends.IsEmpty());
    CHECK(profile.shaderFormats.Count() == 1);
    CHECK(FormatsAre(profile, "Vulkan", formats));
    // 그 밖의 칸은 복사본이다.
    CHECK(profile.bulkAlignment == 8192);
    REQUIRE(profile.textureLodGroups.Find(TextureGroup::World) != nullptr);
    CHECK(profile.textureLodGroups.Find(TextureGroup::World)->maxLodSize == 512);
    const StringView paths[] = {"ForwardPlus", "Deferred"};
    CHECK(NamesAre(settings.renderPaths, paths));
    const StringView never[] = {"/Game/Never/"};
    CHECK(NamesAre(settings.neverCook, never));
    CHECK(settings.cookSoftReferences);
    // 호스트는 그대로다.
    CHECK(host.profile.graphicsBackends.Size() == 2);
    CHECK(host.settings.renderPaths.Size() == 1);
    // 결과는 프로필 규칙을 지킨다(매니페스트 backend 표를 만든다).
    Array<CookedManifestBackend> table(allocator);
    REQUIRE(MakeCookedManifestBackends(allocator, profile, table));
    REQUIRE(table.Size() == 1);
    CHECK(table[0].name.View() == "Vulkan");
    CHECK(!table[0].preview);
}

// 프로젝트가 다층 저장을 쿠킹하면 원천도 그 경로를 더한다(LayeredSurface 8.4절).
TEST(EditorSourceProfile_LayeredRenderPath) {
    SystemAllocator allocator;
    HostProfile host(allocator);
    REQUIRE(host.ready);
    REQUIRE(HostProfile::AddName(allocator, host.settings.renderPaths, "DeferredLayered"));
    TargetProfile profile(allocator);
    CookSettings settings(allocator);
    const StringView formats[] = {"SM6"};
    REQUIRE(
        MakeEditorSourceProfile(host.profile, host.settings, "D3D12", formats, profile, settings));
    const StringView paths[] = {"ForwardPlus", "Deferred", "DeferredLayered"};
    CHECK(NamesAre(settings.renderPaths, paths));
}

TEST(EditorSourceProfile_PreviewDevice) {
    SystemAllocator allocator;
    HostProfile host(allocator);
    REQUIRE(host.ready);
    TargetProfile profile(allocator);
    CookSettings settings(allocator);
    const StringView formats[] = {"GLES31_DEV"};
    REQUIRE(
        MakeEditorSourceProfile(host.profile, host.settings, "OpenGL", formats, profile, settings));
    const StringView backends[] = {"D3D12", "Vulkan"};
    const StringView previews[] = {"OpenGL"};
    CHECK(NamesAre(profile.graphicsBackends, backends));
    CHECK(NamesAre(profile.previewGraphicsBackends, previews));
    // graphics 형식은 그대로, 장치 형식은 바뀌고, 빠진 미리보기(Metal) 칸은 지운다.
    const StringView d3d[] = {"SM6"};
    const StringView vulkan[] = {"VK_SM6"};
    CHECK(FormatsAre(profile, "D3D12", d3d));
    CHECK(FormatsAre(profile, "Vulkan", vulkan));
    CHECK(FormatsAre(profile, "OpenGL", formats));
    CHECK(profile.shaderFormats.Find(StringView("Metal")) == nullptr);
    CHECK(profile.shaderFormats.Count() == 3);
    Array<CookedManifestBackend> table(allocator);
    REQUIRE(MakeCookedManifestBackends(allocator, profile, table));
    REQUIRE(table.Size() == 3);
    CHECK(table[2].name.View() == "OpenGL");
    CHECK(table[2].preview);
    const StringView paths[] = {"ForwardPlus", "Deferred"};
    CHECK(NamesAre(settings.renderPaths, paths));
}

TEST(EditorSourceProfile_Rejects) {
    SystemAllocator allocator;
    HostProfile host(allocator);
    REQUIRE(host.ready);
    TargetProfile profile(allocator);
    CookSettings settings(allocator);
    REQUIRE(profile.id.TryAssign("Before"));
    REQUIRE(HostProfile::AddName(allocator, settings.alwaysCook, "/Game/Before"));
    const StringView good[] = {"VK_SM6"};
    const StringView none[] = {""};
    const StringView lower[] = {"vk_sm6"};
    const StringView twice[] = {"VK_SM6", "VK_SM6"};
    // 미리보기 장치 형식이 남는 graphics 형식과 겹친다(전역 중복).
    const StringView shipped[] = {"SM6"};
    StringView many[CookedManifestMaxFormatsPerBackend + 1];
    const char* const names[] = {"F0", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8",
                                 "F9", "FA", "FB", "FC", "FD", "FE", "FF", "FG"};
    static_assert(sizeof(names) / sizeof(names[0]) == CookedManifestMaxFormatsPerBackend + 1);
    for (usize at = 0; at < CookedManifestMaxFormatsPerBackend + 1; ++at) {
        many[at] = names[at];
    }

    struct Case {
        StringView backend;
        Span<const StringView> formats;
    };
    const Case cases[] = {{"D3D11", good},  {"", good},         {"Vulkan", {}},
                          {"Vulkan", none}, {"Vulkan", lower},  {"Vulkan", twice},
                          {"Vulkan", many}, {"OpenGL", shipped}};
    for (const Case& item : cases) {
        auto made = MakeEditorSourceProfile(host.profile, host.settings, item.backend, item.formats,
                                            profile, settings);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        // 실패하면 out은 그대로다.
        CHECK(profile.id.View() == "Before");
        CHECK(profile.graphicsBackends.IsEmpty());
        REQUIRE(settings.alwaysCook.Size() == 1);
        CHECK(settings.renderPaths.IsEmpty());
    }

    // 상한과 같은 수는 된다.
    REQUIRE(MakeEditorSourceProfile(
        host.profile, host.settings, "Vulkan",
        Span<const StringView>(many, CookedManifestMaxFormatsPerBackend), profile, settings));
}

TEST(EditorSourceProfile_AllocationFailures) {
    SystemAllocator allocator;
    HostProfile host(allocator);
    REQUIRE(host.ready);
    test::NFailAllocator failing(allocator);
    const StringView formats[] = {"GLES31_DEV"};
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        TargetProfile profile(failing);
        CookSettings settings(failing);
        failing.FailOnAttempt(attempt);
        auto made = MakeEditorSourceProfile(host.profile, host.settings, "OpenGL", formats, profile,
                                            settings);
        failing.DisableFailure();
        if (made) {
            CHECK(profile.previewGraphicsBackends.Size() == 1);
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(profile.id.IsEmpty());
        CHECK(settings.renderPaths.IsEmpty());
        ++failures;
        REQUIRE(attempt < 1000);
    }

    CHECK(failures > 0);
}

} // namespace editor_source_profile_tests_file
