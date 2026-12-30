#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// Message Log 등록부와 알림 링크 시험이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절
// d3-D2·d3-D3): 등록 순서·같은 id·빈 id·없는 id, 등록 번호, Show 동작 유무와 보이기 요청, Show
// Message Log 링크가 등록 번호로 listing을 여는 것.

namespace message_log_registry_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView RegistryFirstId = "Sparks";
constexpr StringView RegistrySecondId = "Build";
constexpr StringView RegistryUnknownId = "Missing";
constexpr StringView RegistryNotificationText = "Compile failed";

// 메시지가 없는 시험 listing이다.
class EmptyListing final : public MessageLogListing {
public:
    uint64 Version() const noexcept override {
        return 0;
    }

    usize Count() const noexcept override {
        return 0;
    }

    MessageLogMessageView At(usize index) const noexcept override {
        (void)index;
        return {};
    }

    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override {
        (void)index;
        (void)out;
        return Result<void>::Success();
    }
};

ErrorCode RegistryErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(MessageLogRegistry_RegisterAndUnregister) {
    SystemAllocator allocator;
    MessageLogRegistry registry(allocator);
    EmptyListing first;
    EmptyListing second;
    CHECK(registry.Count() == 0);
    const uint64 empty = registry.Version();
    REQUIRE(registry.Register(RegistryFirstId, Text::FromValue("First"), first));
    REQUIRE(registry.Register(RegistrySecondId, Text::FromValue("Second"), second));
    CHECK(registry.Version() == empty + 2);
    REQUIRE(registry.Count() == 2);
    CHECK(registry.IdAt(0) == RegistryFirstId);
    CHECK(registry.NameAt(0).SourcePattern() == "First");
    CHECK(&registry.ListingAt(0) == &first);
    CHECK(registry.IdAt(1) == RegistrySecondId);
    CHECK(&registry.ListingAt(1) == &second);

    usize index = 0;
    REQUIRE(registry.Find(RegistrySecondId, index));
    CHECK(index == 1);
    CHECK(!registry.Find(RegistryUnknownId, index));

    // 같은 id·빈 id는 거절한다(등록부는 그대로다).
    EmptyListing other;
    CHECK(RegistryErrorOf(registry.Register(RegistryFirstId, Text::FromValue("Again"), other)) ==
          ErrorCode::AlreadyExists);
    CHECK(RegistryErrorOf(registry.Register("", Text::FromValue("Empty"), other)) ==
          ErrorCode::InvalidArgument);
    CHECK(registry.Count() == 2);

    // 해제 뒤 다시 등록하면 뒤에 붙고 등록 번호가 새것이다.
    const uint32 firstSerial = registry.SerialAt(0);
    REQUIRE(registry.Unregister(RegistryFirstId));
    CHECK(RegistryErrorOf(registry.Unregister(RegistryFirstId)) == ErrorCode::NotFound);
    REQUIRE(registry.Count() == 1);
    CHECK(registry.IdAt(0) == RegistrySecondId);
    REQUIRE(registry.Register(RegistryFirstId, Text::FromValue("First"), first));
    CHECK(registry.IdAt(1) == RegistryFirstId);
    CHECK(registry.SerialAt(1) != firstSerial);
}

TEST(MessageLogRegistry_ShowNeedsActionAndRegisteredLog) {
    SystemAllocator allocator;
    MessageLogRegistry registry(allocator);
    EmptyListing first;
    EmptyListing second;
    REQUIRE(registry.Register(RegistryFirstId, Text::FromValue("First"), first));
    REQUIRE(registry.Register(RegistrySecondId, Text::FromValue("Second"), second));

    // 동작이 없으면(셸 밖) 열지 않고 요청도 남기지 않는다.
    usize requested = 0;
    CHECK(!registry.Show(RegistrySecondId));
    CHECK(!registry.TakeShowRequest(requested));

    uint32 opened = 0;
    registry.SetShowAction(
        MessageLogRegistry::ShowAction::CreateLambda([&opened]() noexcept { ++opened; }));
    CHECK(!registry.Show(RegistryUnknownId));
    CHECK(opened == 0);
    const uint64 before = registry.Version();
    REQUIRE(registry.Show(RegistrySecondId));
    CHECK(opened == 1);
    CHECK(registry.Version() == before + 1);
    REQUIRE(registry.TakeShowRequest(requested));
    CHECK(requested == 1);
    // 요청은 한 번만 받는다.
    CHECK(!registry.TakeShowRequest(requested));

    // 등록 번호로 연다. 해제된 번호는 열지 않는다.
    const uint32 firstSerial = registry.SerialAt(0);
    REQUIRE(registry.ShowSerial(firstSerial));
    CHECK(opened == 2);
    REQUIRE(registry.Unregister(RegistryFirstId));
    // 해제된 listing의 남은 요청은 버린다.
    CHECK(!registry.TakeShowRequest(requested));
    CHECK(!registry.ShowSerial(firstSerial));
    CHECK(opened == 2);
}

TEST(MessageLogRegistry_NotificationLinkOpensListing) {
    SystemAllocator allocator;
    MessageLogRegistry registry(allocator);
    EmptyListing first;
    REQUIRE(registry.Register(RegistryFirstId, Text::FromValue("First"), first));
    uint32 opened = 0;
    registry.SetShowAction(
        MessageLogRegistry::ShowAction::CreateLambda([&opened]() noexcept { ++opened; }));

    EditorNotifications notifications;
    ui::NotificationInfo info(allocator);
    info.text = Text::FromValue(RegistryNotificationText);
    // 등록부를 달기 전(셸 밖)과 모르는 id는 링크를 달지 않는다.
    CHECK(!notifications.AddShowMessageLogLink(info, RegistryFirstId));
    CHECK(!info.onHyperlink.IsBound());
    notifications.SetMessageLogs(&registry);
    CHECK(!notifications.AddShowMessageLogLink(info, RegistryUnknownId));
    CHECK(!info.onHyperlink.IsBound());

    REQUIRE(notifications.AddShowMessageLogLink(info, RegistryFirstId));
    REQUIRE(info.onHyperlink.IsBound());
    CHECK(info.hyperlinkText.SourcePattern() == "Show Message Log");
    info.onHyperlink.Execute();
    CHECK(opened == 1);
    usize requested = 1;
    REQUIRE(registry.TakeShowRequest(requested));
    CHECK(requested == 0);

    // 뗀 뒤(셸 끝)에는 남은 링크가 아무것도 열지 않는다.
    notifications.Detach();
    info.onHyperlink.Execute();
    CHECK(opened == 1);

    // 다시 단 뒤에도 해제된 listing의 링크는 열지 않는다.
    notifications.SetMessageLogs(&registry);
    REQUIRE(registry.Unregister(RegistryFirstId));
    REQUIRE(registry.Register(RegistryFirstId, Text::FromValue("First"), first));
    info.onHyperlink.Execute();
    CHECK(opened == 1);
}

} // namespace message_log_registry_tests_file
