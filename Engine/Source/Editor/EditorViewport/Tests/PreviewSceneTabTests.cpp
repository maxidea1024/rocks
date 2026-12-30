#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/Overlay.h>

#include <Base/InitializerList.h>

// Preview Scene Settings 탭의 내용을 창의 요소와 함께 놓는 시험이다(Docs/Design/AnimationGraph
// 27.5절). 창을 여는 시험은 MeshPreviewSceneTabTests에 있다.
namespace preview_scene_tab_tests_file {

using namespace rocks;
using editor::PreviewSceneSettings;
using editor::PreviewSceneTab;
using ElementResult = Result<SharedPtr<ui::Element>>;

namespace {

// 설정 없이 빈 내용을 만든다.
struct EmptyViewports final : editor::EditorViewportModuleApi {
    explicit EmptyViewports(Allocator& memory) noexcept : allocator(memory) {
    }

    Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(editor::PreviewSceneSettingsArgs args) noexcept override {
        ++asked;
        return SharedPtr<PreviewSceneSettings>::TryMake(allocator, allocator, args.shaper,
                                                        ui::Platform{});
    }

    Result<void> StorePreviewRig(config::ConfigContext&,
                                 const editor::PreviewRigState&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SelectPreviewProfile(config::ConfigContext&, usize) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator;
    uint32 asked = 0;
};

} // namespace

// 처음 만들 때 한 번 감싼다. 실패하면 다음에 열 때 다시 한다.
TEST(PreviewSceneTab_WrapsTheSettings) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    EmptyViewports viewports(allocator);
    uint32 wraps = 0;
    bool fails = true;
    const ui::Element* inside = nullptr;
    PreviewSceneTab tab;
    REQUIRE(tab.Start({.viewports = &viewports,
                       .shaper = shaper.Value(),
                       .wrap = Delegate<ElementResult(const SharedPtr<ui::Element>&)>::CreateLambda(
                           [&](const SharedPtr<ui::Element>& settings) noexcept {
                               ++wraps;
                               inside = settings.Get();
                               if (fails) {
                                   return ElementResult::Failure(ErrorCode::OutOfMemory);
                               }

                               auto box = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
                               return box && box.Value()->TryAddChild(settings)
                                          ? ElementResult::Success(
                                                SharedPtr<ui::Element>(box.Value()))
                                          : ElementResult::Failure(ErrorCode::OutOfMemory);
                           })}));
    CHECK(tab.Content().Error() == ErrorCode::OutOfMemory);
    CHECK(wraps == 1 && tab.Settings() == nullptr);

    fails = false;
    const auto content = tab.Content();
    REQUIRE(content);
    CHECK(wraps == 2 && viewports.asked == 2);
    REQUIRE(tab.Settings() != nullptr);
    CHECK(tab.Settings() == inside && content.Value().Get() != inside);
    // 탭을 닫았다 열어도 같은 내용이다.
    const auto again = tab.Content();
    REQUIRE(again);
    CHECK(again.Value().Get() == content.Value().Get() && wraps == 2 && viewports.asked == 2);
    tab.Release();
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
}

} // namespace preview_scene_tab_tests_file
