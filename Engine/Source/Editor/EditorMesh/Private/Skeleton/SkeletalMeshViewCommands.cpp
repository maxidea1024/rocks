#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshViewCommands.h"

#include "../MeshEditorWindow.h"
#include "SkeletalMeshViewTool.h"

#include <Core/Move.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace skeletal_mesh_view_commands_file {

namespace {

// UE SAnimationEditorViewport.cpp의 글이다.
constexpr TextLiteral SkeletalMeshHeading =
    Loc("SkeletalMeshEditor.Show.SkeletalMesh", "Skeletal Mesh");

constexpr SkeletonViewCommandRange Range{.domain = SkeletalMeshShowBonesCommand.high,
                                         .first = SkeletalMeshShowBonesCommand.low};
static_assert(Range.Id(SkeletonViewCommand::DrawAllBones) == SkeletalMeshDrawAllBonesCommand &&
                  Range.Id(SkeletonViewCommand::NoLocalAxes) == SkeletalMeshNoLocalAxesCommand,
              "The mesh editor command ids follow the order of SkeletonViewCommand");

class WindowSkeletonView final : public SkeletonViewFinder {
public:
    WindowSkeletonView(const WeakPtr<MeshEditorWindow>& window,
                       const SharedPtr<ui::CommandSet>& set) noexcept
        : window_(window), set_(set) {
    }

    SkeletonViewControl* Find() const noexcept override {
        const SharedPtr<MeshEditorWindow> window = window_.Lock();
        return window ? window->SkeletalViewTool() : nullptr;
    }

private:
    WeakPtr<MeshEditorWindow> window_;
    // 목록은 셋을 참조로 쥔다. 목록의 동작이 이 객체를 쥐므로 목록이 부서질 때 함께 놓는다.
    SharedPtr<ui::CommandSet> set_;
};

} // namespace

} // namespace skeletal_mesh_view_commands_file

using namespace skeletal_mesh_view_commands_file;

Result<void> DefineSkeletalMeshViewCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    return DefineSkeletonViewCommands(set, Range, Text(category));
}

Result<void> MapSkeletalMeshViewCommands(ui::CommandList& list,
                                         const SharedPtr<ui::CommandSet>& set,
                                         const WeakPtr<MeshEditorWindow>& window,
                                         Allocator& allocator) noexcept {
    auto finder = SharedPtr<WindowSkeletonView>::TryMake(allocator, window, set);
    return finder ? MapSkeletonViewCommands(
                        list, Range, SharedPtr<const SkeletonViewFinder>(Move(finder.Value())))
                  : Result<void>::Failure(finder.Error());
}

Result<void> FillSkeletalMeshShowMenu(ui::MenuBuilder& menu,
                                      const SharedPtr<ui::CommandList>& commands,
                                      const WeakPtr<MeshEditorWindow>& window,
                                      Allocator& allocator) noexcept {
    auto finder =
        SharedPtr<WindowSkeletonView>::TryMake(allocator, window, SharedPtr<ui::CommandSet>());
    if (!finder) {
        return Result<void>::Failure(finder.Error());
    }

    menu.BeginSection(Text(SkeletalMeshHeading));
    AddSkeletonViewMenu(menu, commands, Range,
                        SharedPtr<const SkeletonViewFinder>(Move(finder.Value())), allocator);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
