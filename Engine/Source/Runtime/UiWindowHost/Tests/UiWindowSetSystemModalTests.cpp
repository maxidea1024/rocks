#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 시스템 모달 task다(Docs/Design/RocksStrata 23장 STD59 — UE FScopedSystemModalMode): Post는 바로
// 돌지 않고 Step 끝에 돈다, 모든 창의 팝업을 닫는다, owner 밖 창만 입력을 끄고 끝나면 켠다, task
// 안에서 맡긴 task는 다음 Step, owner가 빠지면 빈 owner, 범위 동안 OS 파일 끌기 거부, 입력을 끌 수
// 없는 창, 서비스 경로와 뗀 서비스, 빈 task. OS 창 대신 호출을 세는 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_system_modal_tests_file {

namespace {

constexpr uint32 SystemModalFakeWidth = 160;
constexpr uint32 SystemModalFakeHeight = 120;

// 입력 켜기·끄기를 세고 OS 파일 끌기 처리기를 붙잡는 가짜 창이다.
class FakeSystemModalWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return SystemModalFakeWidth;
    }

    uint32 Height() const noexcept override {
        return SystemModalFakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    // owner 판정에 쓰도록 자기 주소를 OS 핸들로 준다.
    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {const_cast<FakeSystemModalWindow*>(this), nullptr};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&& handler) noexcept override {
        drag = Move(handler);
        return Result<void>::Success();
    }

    Result<void> SetInputEnabled(bool value) noexcept override {
        if (unsupported) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        ++toggles;
        enabled = value;
        return Result<void>::Success();
    }

    OsFileDragHandler drag;
    bool unsupported = false;
    bool enabled = true;
    int toggles = 0;
};

// 팝업 닫기 요청을 세는 창 내용이다.
class PopupCounter final : public Element {
    ROCKS_UI_ELEMENT(PopupCounter, Element)

public:
    using Element::Element;

    void DismissHostedPopups() noexcept override {
        ++dismissals;
    }

    int dismissals = 0;
};

// 가짜 창 둘(주 창 A·둘째 B)로 연 집합이다.
struct SystemModalScene {
    explicit SystemModalScene(Allocator& allocator, bool unsupported = false) noexcept
        : renderer(allocator), icons(allocator, renderer),
          windows(allocator, renderer, {}, icons, {}) {
        windows.SetOsFileDragEnabled(true);
        auto firstContent = SharedPtr<PopupCounter>::TryMake(allocator, allocator);
        auto secondContent = SharedPtr<PopupCounter>::TryMake(allocator, allocator);
        auto firstNative = UniquePtr<FakeSystemModalWindow>::TryMake(allocator);
        auto secondNative = UniquePtr<FakeSystemModalWindow>::TryMake(allocator);
        if (!firstContent || !secondContent || !firstNative || !secondNative) {
            return;
        }

        firstNative.Value()->unsupported = unsupported;
        secondNative.Value()->unsupported = unsupported;
        a = firstNative.Value().Get();
        b = secondNative.Value().Get();
        contentA = firstContent.Value();
        contentB = secondContent.Value();
        auto addedA = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())), contentA,
                                  Invariant("A"));
        auto addedB = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())), contentB,
                                  Invariant("B"));
        if (!addedA || !addedB) {
            return;
        }

        windowA = addedA.Value();
        windowB = addedB.Value();
        ready = static_cast<bool>(windows.Step());
    }

    SystemModalService* ServiceOf(const Element& element) const noexcept {
        const UiHostServices* host = element.FindUiHostServices();
        return host != nullptr ? host->SystemModal().Get() : nullptr;
    }

    NullUiRenderer renderer;
    VectorImageAtlas icons;
    UiWindowSet windows;
    SharedPtr<PopupCounter> contentA;
    SharedPtr<PopupCounter> contentB;
    FakeSystemModalWindow* a = nullptr;
    FakeSystemModalWindow* b = nullptr;
    UiWindow* windowA = nullptr;
    UiWindow* windowB = nullptr;
    bool ready = false;
};

} // namespace

TEST(UiWindowHost_SystemModalRunsAfterFrame) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* service = scene.ServiceOf(*scene.contentA);
    REQUIRE(service != nullptr);

    // task 안에서 본 상태다.
    struct Seen {
        int runs = 0;
        int nestedRuns = 0;
        void* owner = nullptr;
        bool modal = false;
        bool ownerEnabled = false;
        bool otherEnabled = true;
        int dismissedA = 0;
        int dismissedB = 0;
        bool dragAccepted = true;
        bool nestedPosted = false;
    } seen;
    SystemModalScene* at = &scene;
    Seen* record = &seen;
    REQUIRE(service->Post(SystemModalTask::CreateLambda(
        [at, record, service](const SystemModalOwner& owner) noexcept {
            ++record->runs;
            record->owner = owner.window;
            record->modal = at->windows.IsSystemModal();
            record->ownerEnabled = at->a->enabled;
            record->otherEnabled = at->b->enabled;
            record->dismissedA = at->contentA->dismissals;
            record->dismissedB = at->contentB->dismissals;
            // 범위 동안 OS 파일 끌기는 거부된다(대화상자 루프 안 재진입).
            record->dragAccepted =
                at->b->drag.Execute(platform::OsFileDragPhase::Enter, IntVec2{4, 4}, {});
            // task 안에서 맡긴 task는 다음 Step에 돈다.
            record->nestedPosted = static_cast<bool>(service->Post(SystemModalTask::CreateLambda(
                [record](const SystemModalOwner&) noexcept { ++record->nestedRuns; })));
        })));

    // 맡긴 자리에서는 돌지 않는다.
    CHECK(seen.runs == 0 && !scene.windows.IsSystemModal());
    REQUIRE(scene.windows.Step());
    CHECK(seen.runs == 1 && seen.owner == static_cast<void*>(scene.a) && seen.modal);
    CHECK(seen.ownerEnabled && !seen.otherEnabled && scene.a->toggles == 0);
    CHECK(seen.dismissedA == 1 && seen.dismissedB == 1 && !seen.dragAccepted);
    CHECK(seen.nestedPosted && seen.nestedRuns == 0);
    // 끝나면 끈 창을 켜고 범위를 닫는다.
    CHECK(scene.b->enabled && scene.b->toggles == 2 && !scene.windows.IsSystemModal());

    REQUIRE(scene.windows.Step());
    CHECK(seen.nestedRuns == 1 && seen.runs == 1);
    REQUIRE(scene.windows.Step());
    CHECK(seen.nestedRuns == 1);
}

TEST(UiWindowHost_SystemModalOwnerAndErrors) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* serviceB = scene.ServiceOf(*scene.contentB);
    REQUIRE(serviceB != nullptr);
    CHECK(scene.windows.PostSystemModal(*scene.windowA, SystemModalTask{}).Error() ==
          ErrorCode::InvalidArgument);

    // owner(B)가 task 전에 빠지면 빈 owner로 돈다.
    void* owner = scene.a;
    int runs = 0;
    REQUIRE(serviceB->Post(
        SystemModalTask::CreateLambda([&owner, &runs](const SystemModalOwner& given) noexcept {
            owner = given.window;
            ++runs;
        })));
    SharedPtr<SystemModalService> kept = scene.contentB->FindUiHostServices()->SystemModal();
    scene.windows.Remove(*scene.windowB);
    REQUIRE(scene.windows.Step());
    CHECK(runs == 1 && owner == nullptr);
    // A는 owner가 아니었으므로 꺼졌다 켜졌다.
    CHECK(scene.a->enabled && scene.a->toggles == 2);

    // 뗀 서비스(빠진 창)는 NotFound다.
    auto late = kept->Post(SystemModalTask::CreateLambda([](const SystemModalOwner&) noexcept {}));
    CHECK(!late && late.Error() == ErrorCode::NotFound);
}

TEST(UiWindowHost_SystemModalWithoutInputDisable) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator, true);
    REQUIRE(scene.ready);
    int runs = 0;
    bool otherEnabled = false;
    FakeSystemModalWindow* other = scene.b;
    REQUIRE(scene.windows.PostSystemModal(
        *scene.windowA, SystemModalTask::CreateLambda(
                            [&runs, &otherEnabled, other](const SystemModalOwner&) noexcept {
                                ++runs;
                                otherEnabled = other->enabled;
                            })));
    REQUIRE(scene.windows.Step());
    // 입력을 끌 수 없는 플랫폼도 task는 돈다(Info 한 번 — 창은 켜진 채).
    CHECK(runs == 1 && otherEnabled && !scene.windows.IsSystemModal());
}

} // namespace window_system_modal_tests_file

} // namespace rocks::ui
