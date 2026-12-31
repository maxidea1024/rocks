#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationSkeletonCommands.h"
#include "AnimationBlendWindowTestBench.h"
#include "AnimationCompositionPreviewTestBench.h"
#include "AnimationGraphPreviewTestBench.h"
#include "AnimationPreviewSkeletonTestBench.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 세 창의 Show 메뉴에 든 Bones 메뉴다(Docs/Design/AnimationGraph 23.8.1절). 줄의 이름과 표시는 메시
// 편집기의 시험(SkeletalMeshViewCommandsTests.cpp)이 본다.
namespace animation_skeleton_menu_tests_file {

using namespace rocks;
using namespace rocks::editor;
using animation_blend_window_test_support::BlendWindowBench;
using animation_composition_preview_test_support::CompositionPreviewBench;
using animation_graph_editor_test_support::GraphPreviewBench;
using animation_preview_skeleton_test_support::AntId;
using animation_preview_skeleton_test_support::BearId;
using animation_preview_skeleton_test_support::FixedId;
using animation_preview_skeleton_test_support::SkeletonBench;

namespace {

// 창 위에 Bones 메뉴를 편다. 장면보다 먼저 부순다.
template <class Bench>
class BonesMenu final {
public:
    BonesMenu(Bench& bench, uint64 domain) noexcept : bench_(bench), domain_(domain) {
    }

    ~BonesMenu() noexcept {
        if (anchor_) {
            anchor_->DisconnectMenu();
            CHECK(bench_.root->RemoveChild(*anchor_));
        }
    }

    BonesMenu(const BonesMenu&) = delete;
    BonesMenu& operator=(const BonesMenu&) = delete;

    bool Open() noexcept {
        auto made = ui::MenuAnchor::MakeContextAnchor(bench_.screen.allocator);
        if (anchor_ || !made || !bench_.root->TryAddChild(made.Value())) {
            return false;
        }

        anchor_ = made.Value();
        anchor_->SetMenuFactory(
            ui::MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return Make(); }));
        if (!bench_.screen.Paint() || !anchor_->OpenAt({20.0f, 20.0f}) || !bench_.screen.Paint()) {
            return false;
        }

        bones_ = BlendWindowBench::FindRow(anchor_->MenuContent(), "Bones");
        return bones_ != nullptr && bones_->HasSubMenu() && bones_->OpenSubMenuFocused(0) &&
               bench_.screen.Paint() && bones_->IsOpen();
    }

    ui::MenuRow* Row(StringView text) const noexcept {
        return BlendWindowBench::FindRow(bones_->MenuContent(), text);
    }

    ui::SpinBox* BoneSize() const noexcept {
        return FindSpin(bones_->MenuContent());
    }

private:
    using Made = Result<SharedPtr<ui::Element>>;

    static ui::SpinBox* FindSpin(ui::Element* element) noexcept {
        auto* found = element != nullptr ? ui::ElementCast<ui::SpinBox>(element) : nullptr;
        const usize count = element != nullptr ? element->ChildCount() : 0;
        for (usize index = 0; found == nullptr && index < count; ++index) {
            found = FindSpin(element->ChildAt(index));
        }

        return found;
    }

    Made Make() noexcept {
        Allocator& allocator = bench_.screen.allocator;
        auto context =
            ui::MenuContext::ForElement(allocator, *anchor_, bench_.screen.MakeShaper(), *anchor_);
        if (!context) {
            return Made::Failure(context.Error());
        }

        ui::MenuBuilder menu(context.Value(), anchor_.Get());
        if (auto added = AddAnimationSkeletonMenu(menu, bench_.content.commands, domain_,
                                                  bench_.Preview().Panel(), allocator);
            !added) {
            return Made::Failure(added.Error());
        }

        auto panel = menu.MakePanel();
        return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                     : Made::Failure(panel.Error());
    }

    Bench& bench_;
    uint64 domain_;
    SharedPtr<ui::MenuAnchor> anchor_;
    // 연 메뉴의 줄이다.
    ui::MenuRow* bones_ = nullptr;
};

// 메뉴의 줄이 그 창의 뼈대를 바꾼다. 본 크기 칸도 켜져 있다.
template <class Bench>
void CheckMenu(Bench& bench, uint64 domain) noexcept {
    BonesMenu<Bench> menu(bench, domain);
    REQUIRE(menu.Open());
    const ui::SpinBox* const size = menu.BoneSize();
    REQUIRE(size != nullptr);
    CHECK(size->IsEnabled() && size->Value() == 1.0);

    ui::MenuRow* const sockets = menu.Row("Sockets");
    REQUIRE(sockets != nullptr);
    CHECK(sockets->IsEnabled() && !sockets->IsChecked());
    sockets->Invoke();
    REQUIRE(bench.screen.Paint());
    const Guid id =
        SkeletonViewCommandRange{.domain = domain, .first = AnimationSkeletonFirstCommand}.Id(
            SkeletonViewCommand::ShowSockets);
    CHECK(bench.Preview().Panel()->Skeleton()->AreSocketsShown() &&
          bench.content.commands->IsChecked(id));
}

// 본 크기 칸을 누르고 오른쪽으로 끈다. 놓지는 않는다. 끈 자리를 준다.
Vec2 DragSize(SkeletonBench& bench, const ui::SpinBox& size) noexcept {
    constexpr float Threshold = 10.0f;
    constexpr float Dragged = 40.0f;
    const Vec2 from = SkeletonBench::CenterOf(size);
    const Vec2 last{from.x + Dragged, from.y};
    CHECK(bench.screen.Down(from) && bench.screen.MoveTo({from.x + Threshold, from.y}) &&
          bench.screen.MoveTo(last));
    CHECK(size.IsDragging());
    return last;
}

} // namespace

TEST(EditorAnimation_SkeletonMenuInTheBlendWindow) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    CheckMenu(bench, AnimationBlendEditorCommandDomain);
}

TEST(EditorAnimation_SkeletonMenuInTheCompositionWindow) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    CheckMenu(bench, AnimationCompositionEditorCommandDomain);
}

TEST(EditorAnimation_SkeletonMenuInTheGraphWindow) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    CheckMenu(bench, AnimationGraphEditorCommandDomain);
}

// 끄는 동안에는 화면만 바뀌고, 놓으면 메시에 실행 취소 한 단계로 쓴다.
TEST(EditorAnimation_SkeletonMenuDragsTheBoneSize) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    BonesMenu<SkeletonBench> menu(bench, AnimationBlendEditorCommandDomain);
    REQUIRE(menu.Open());
    const ui::SpinBox* const size = menu.BoneSize();
    REQUIRE(size != nullptr);
    const usize records = bench.assets.History().UndoCount();
    const Vec2 last = DragSize(bench, *size);
    const double dragged = bench.Skeleton().BoneSize().Value();
    CHECK(dragged > 1.0 && bench.SavedSize(AntId) == 1.0f &&
          bench.assets.History().UndoCount() == records);
    REQUIRE(bench.screen.Up(last));
    CHECK(bench.SavedSize(AntId) == static_cast<float>(dragged) &&
          bench.assets.History().UndoCount() == records + 1);
}

// 끌기를 그만두면 화면도 칸도 앞의 값이고 메시에는 쓰지 않는다.
TEST(EditorAnimation_SkeletonMenuCancelsTheDrag) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    BonesMenu<SkeletonBench> menu(bench, AnimationBlendEditorCommandDomain);
    REQUIRE(menu.Open());
    const ui::SpinBox* const size = menu.BoneSize();
    REQUIRE(size != nullptr);
    const usize records = bench.assets.History().UndoCount();
    const Vec2 last = DragSize(bench, *size);
    REQUIRE(bench.Skeleton().BoneSize().Value() > 1.0 &&
            bench.screen.Send(ui::PointerEventType::Cancel, last));
    CHECK(bench.Skeleton().BoneSize().Value() == 1.0 && size->Value() == 1.0);
    CHECK(bench.SavedSize(AntId) == 1.0f && bench.assets.History().UndoCount() == records);
}

// 끄는 동안 메시가 바뀌면 어느 메시에도 쓰지 않고, 칸은 새 메시의 값을 보인다.
TEST(EditorAnimation_SkeletonMenuDropsTheDragOfAnotherMesh) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    REQUIRE(bench.assets.Change<SkeletalMesh>(bench.assets.Asset(BearId),
                                              [](SkeletalMesh& value) noexcept {
                                                  value.boneDrawSize = 2.0f;
                                                  return true;
                                              }));
    BonesMenu<SkeletonBench> menu(bench, AnimationBlendEditorCommandDomain);
    REQUIRE(menu.Open());
    const ui::SpinBox* const size = menu.BoneSize();
    REQUIRE(size != nullptr);
    const Vec2 last = DragSize(bench, *size);
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle() && bench.screen.Up(last));
    CHECK(bench.SavedSize(AntId) == 1.0f && bench.SavedSize(BearId) == 2.0f);
    CHECK(bench.Skeleton().BoneSize().Value() == 2.0 && size->Value() == 2.0);
}

} // namespace animation_skeleton_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
