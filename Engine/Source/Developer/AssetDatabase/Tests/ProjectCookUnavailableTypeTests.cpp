#include "PluginTypeTestSupport.h"

#include <AssetDatabase/CookUnavailableType.h>
#include <AssetDatabase/ProjectCookPluginMounts.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 쿠킹 대상의 게임이 모르는 플러그인 타입 모으기 시험이다(Docs/Design/BuildTargets 3.15절 BD66):
// 꺼진 플러그인, 켜진 플러그인의 Editor 모듈과 다른 플랫폼 전용 모듈, 구성 하나에서만 켜진
// 플러그인, 지운 타입, 번호 파일이 없거나 깨진 모듈, 할당 실패.
using namespace rocks;
namespace project_cook_unavailable_tests_file {

namespace {

using plugin_type_test::WritePluginFile;

// Stones(기본 켬)의 모듈마다 타입 하나이고, StoneEditor에는 지운 타입이 하나 더 있다. 번호 순서는
// 모듈 순서와 거꾸로다(정렬 확인).
constexpr StringView RuntimeId = "50000000000000000000000000000001";
constexpr StringView EditorId = "40000000000000000000000000000001";
constexpr StringView RetiredId = "40000000000000000000000000000002";
constexpr StringView PhoneId = "30000000000000000000000000000001";
constexpr StringView ServerId = "20000000000000000000000000000001";

TypeId Id(StringView text) noexcept {
    auto parsed = TryParseGuid(text);
    CHECK(parsed);
    return parsed ? parsed.Value() : TypeId{};
}

struct UnavailableScene {
    UnavailableScene(Allocator& sceneAllocator, const char* tag) noexcept
        : allocator(sceneAllocator), root(tag), layout(allocator) {
        auto project = TryFormat(allocator, "{}/Project", root.Root());
        ready = root.made && project &&
                WriteProject("{ \"name\": \"Stones\", \"enabled\": true }") &&
                Write("Plugins/Stones", "Stones.rocksplugin",
                      "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                      "\"friendlyName\": \"Stones and Moss\", \"modules\": [ "
                      "{ \"name\": \"StoneRuntime\", \"type\": \"Runtime\" }, "
                      "{ \"name\": \"StoneEditor\", \"type\": \"Editor\" }, "
                      "{ \"name\": \"StonePhone\", \"type\": \"Runtime\", \"platforms\": "
                      "[\"Android\"] }, "
                      "{ \"name\": \"StoneServer\", \"type\": \"ServerOnly\" }, "
                      "{ \"name\": \"StonePlain\", \"type\": \"Editor\" } ] }\n") &&
                WriteTypes("StoneRuntime", "rocks::StoneWall", RuntimeId, false) &&
                WriteTypes("StoneEditor", "rocks::stones::StoneBrush", EditorId, true) &&
                WriteTypes("StonePhone", "rocks::PhoneStone", PhoneId, false) &&
                WriteTypes("StoneServer", "rocks::StoneKeeper", ServerId, false) &&
                layout.Initialize(project.Value().View(), StringView());
    }

    bool Write(StringView folder, StringView name, StringView text) noexcept {
        auto path = TryFormat(allocator, "{}/Project{}{}", root.Root(),
                              folder.IsEmpty() ? StringView() : StringView("/"), folder);
        return path && WritePluginFile(allocator, path.Value().View(), name, text);
    }

    bool WriteProject(StringView plugins) noexcept {
        auto text = TryFormat(allocator,
                              "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": "
                              "[ {} ] }}\n",
                              plugins);
        return text && Write("", "Quarry.rocksproject", text.Value().View());
    }

    // 모듈의 번호 파일이다. withRetired면 지운 타입 하나를 더한다.
    bool WriteTypes(StringView module, StringView name, StringView id, bool withRetired) noexcept {
        auto folder = TryFormat(allocator, "Plugins/Stones/Source/{}", module);
        auto file = TryFormat(allocator, "{}.rocksids.json", module);
        auto retired = TryFormat(allocator,
                                 ", {{ \"kind\": \"type\", \"name\": \"rocks::OldBrush\", \"id\": "
                                 "\"{}\", \"retired\": true }}",
                                 RetiredId);
        if (!folder || !file || !retired) {
            return false;
        }

        auto text = TryFormat(allocator,
                              "{{ \"schema\": 1, \"entries\": [ {{ \"kind\": \"type\", \"name\": "
                              "\"{}\", \"id\": \"{}\" }}{} ] }}\n",
                              name, id, withRetired ? retired.Value().View() : StringView());
        return text && Write(folder.Value().View(), file.Value().View(), text.Value().View());
    }

    Allocator& allocator;
    asset_database_test::TempProject root;
    ProjectLayout layout;
    bool ready = false;
};

} // namespace

// 켜진 플러그인은 게임에 들지 않는 모듈의 타입만이다. 서버 전용 모듈은 드는 것으로 본다. 지운
// 타입과 번호 파일이 없는 모듈은 없다.
TEST(ProjectCookUnavailable_ModulesOutsideTheGame) {
    SystemAllocator allocator;
    UnavailableScene scene(allocator, "cook-unavailable-modules");
    REQUIRE(scene.ready);
    ProjectCookPluginMounts cook(allocator);
    REQUIRE(cook.Collect(scene.layout, "Windows"));
    const Span<const CookUnavailableType> types = cook.UnavailableTypes();
    REQUIRE(types.Size() == 2);
    CHECK(types[0].type == Id(PhoneId) && types[1].type == Id(EditorId));
    for (const CookUnavailableType& row : types) {
        CHECK(row.isPluginEnabled && row.plugin.View() == "Stones and Moss");
    }

    CHECK(types[0].module.View() == "StonePhone" && types[1].module.View() == "StoneEditor");
    CHECK(types[1].typeName.View() == "Stone Brush");
    CHECK(FindCookUnavailableType(types, Id(EditorId)) == &types[1]);
    for (const StringView id : {RuntimeId, ServerId, RetiredId}) {
        CHECK(FindCookUnavailableType(types, Id(id)) == nullptr);
    }

    CHECK(FindCookUnavailableType({}, Id(EditorId)) == nullptr);

    // 그 플랫폼의 게임에는 든다.
    REQUIRE(cook.Collect(scene.layout, "Android"));
    REQUIRE(cook.UnavailableTypes().Size() == 1);
    CHECK(cook.UnavailableTypes()[0].type == Id(EditorId));
}

// 꺼진 플러그인은 모듈 모두다. 에디터에서만 켜도 게임에서는 꺼진 것이고, 구성 하나에서라도 켜지면
// 켜진 것이다.
TEST(ProjectCookUnavailable_DisabledPlugin) {
    SystemAllocator allocator;
    UnavailableScene scene(allocator, "cook-unavailable-disabled");
    REQUIRE(scene.ready);
    ProjectCookPluginMounts cook(allocator);
    const StringView off[] = {
        "{ \"name\": \"Stones\", \"enabled\": false }",
        "{ \"name\": \"Stones\", \"enabled\": true, \"targets\": [\"Editor\"] }"};
    for (const StringView reference : off) {
        REQUIRE(scene.WriteProject(reference));
        REQUIRE(cook.Collect(scene.layout, "Windows"));
        const Span<const CookUnavailableType> types = cook.UnavailableTypes();
        REQUIRE(types.Size() == 4);
        const StringView expected[] = {ServerId, PhoneId, EditorId, RuntimeId};
        for (usize index = 0; index < types.Size(); ++index) {
            CHECK(types[index].type == Id(expected[index]) && !types[index].isPluginEnabled);
        }
    }

    REQUIRE(scene.WriteProject(
        "{ \"name\": \"Stones\", \"enabled\": true, \"configurations\": [\"Release\"] }"));
    REQUIRE(cook.Collect(scene.layout, "Windows"));
    REQUIRE(cook.UnavailableTypes().Size() == 2);
    CHECK(cook.UnavailableTypes()[0].isPluginEnabled);
}

// 게임에 들지 않는 모듈의 번호 파일을 읽지 못하면 쿠킹이 멈춘다(검사가 말없이 빠지지 않게). 드는
// 모듈의 파일은 읽지 않는다.
TEST(ProjectCookUnavailable_DamagedTypeFile) {
    SystemAllocator allocator;
    UnavailableScene scene(allocator, "cook-unavailable-damaged");
    REQUIRE(scene.ready);
    ProjectCookPluginMounts cook(allocator);
    REQUIRE(scene.Write("Plugins/Stones/Source/StoneRuntime", "StoneRuntime.rocksids.json", "{"));
    REQUIRE(cook.Collect(scene.layout, "Windows"));
    CHECK(cook.UnavailableTypes().Size() == 2);

    const auto isRefused = [&]() noexcept {
        auto damaged = cook.Collect(scene.layout, "Windows");
        return !damaged && damaged.Error() == ErrorCode::CorruptData &&
               cook.UnavailableTypes().IsEmpty() && cook.Disabled().IsEmpty() &&
               cook.ErrorText().Contains("StoneEditor.rocksids.json");
    };
    REQUIRE(scene.Write("Plugins/Stones/Source/StoneEditor", "StoneEditor.rocksids.json", "{"));
    CHECK(isRefused());
    // 번호 하나만 틀려도 그 타입의 검사가 빠지므로 같다.
    REQUIRE(scene.WriteTypes("StoneEditor", "rocks::stones::StoneBrush", "bad", true));
    CHECK(isRefused());
}

TEST(ProjectCookUnavailable_AllocationFailures) {
    SystemAllocator allocator;
    UnavailableScene scene(allocator, "cook-unavailable-nfail");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ProjectCookPluginMounts cook(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> collected = cook.Collect(scene.layout, "Windows");
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(collected);
            CHECK(cook.UnavailableTypes().Size() == 2);
            break;
        }

        ++failures;
        CHECK(!collected && collected.Error() == ErrorCode::OutOfMemory);
        CHECK(cook.UnavailableTypes().IsEmpty());
    }

    CHECK(failures > 0);
}

} // namespace project_cook_unavailable_tests_file
