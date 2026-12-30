#pragma once

#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "../Private/Preview/AnimationSkeletonCommands.h"
#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "../Private/Preview/AnimationSkeletonTreePanel.h"
#include "../Private/Preview/AnimationSkeletonTreeTab.h"
#include "AnimationBlendPreviewTestBench.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>
#include <SkeletonView/SkeletonTreeRowView.h>
#include <SkeletonView/SkeletonTreeView.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <SkeletonView/SkeletonViewOverlay.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>

// 애니메이션 미리 보기의 뼈대와 Skeleton Tree 탭의 시험이 함께 쓰는 장면이다
// (Docs/Design/AnimationGraph 23.8절). 창은 블렌드 창이다.
namespace rocks::editor::animation_preview_skeleton_test_support {

using namespace animation_blend_preview_test_support;

// 메시와 스켈레톤 에셋에도 로드한 메시와 같은 본이 있는 장면이다.
struct SkeletonBench : BlendPreviewBench {
    SkeletonBench() noexcept : out(screen.allocator) {
        ready = ready &&
                assets.Change<rocks::Skeleton>(assets.Asset(SkeletonId),
                                               [this](rocks::Skeleton& value) noexcept {
                                                   return AddPreviewBones(assets, value.bones);
                                               }) &&
                AddMeshBones(assets, AntId);
    }

    Name Intern(StringView text) noexcept {
        const auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 저장하지 않고 소켓을 더한다.
    template <class Asset>
    bool AddSocket(uint64 id, StringView name) noexcept {
        BoneSocket socket;
        socket.name = Intern(name);
        socket.boneName = Intern("arm");
        return assets.Change<Asset>(assets.Asset(id), [&socket](Asset& value) noexcept {
            return value.sockets.TryPushBack(socket).IsOk();
        });
    }

    AnimationPreviewSkeleton& Skeleton() noexcept {
        return *Preview().Panel()->Skeleton();
    }

    bool HasItem(SkeletonItemKind kind, StringView name) noexcept {
        return Skeleton().Model().Find({.kind = kind, .name = Intern(name)}) != NoSkeletonItem;
    }

    bool Draw() noexcept {
        out.Clear();
        return Skeleton().DrawElements(render::ViewDesc{}, out).IsOk();
    }

    usize Lines() const noexcept {
        return out.Lines(render::RenderDepthGroup::Foreground).Size();
    }

    static constexpr Guid SkeletonCommand(SkeletonViewCommand command) noexcept {
        return SkeletonViewCommandRange{.domain = AnimationBlendEditorCommandDomain,
                                        .first = AnimationSkeletonFirstCommand}
            .Id(command);
    }

    bool RunSkeleton(SkeletonViewCommand command) noexcept {
        const ui::CommandList& commands = *content.commands;
        return commands.IsEnabled(SkeletonCommand(command)) &&
               commands.Execute(SkeletonCommand(command));
    }

    bool IsSkeletonChecked(SkeletonViewCommand command) const noexcept {
        return content.commands->IsChecked(SkeletonCommand(command));
    }

    // 에셋에 적힌 본 크기다.
    float SavedSize(uint64 mesh) noexcept {
        float size = 0.0f;
        CHECK(
            assets.Change<SkeletalMesh>(assets.Asset(mesh), [&size](SkeletalMesh& value) noexcept {
                size = value.boneDrawSize;
                return true;
            }));
        return size;
    }

    SkeletonItemRef Ref(SkeletonItemKind kind, StringView name) noexcept {
        return {.kind = kind, .name = Intern(name)};
    }

    SkeletonItemRef Bone(StringView name) noexcept {
        return Ref(SkeletonItemKind::Bone, name);
    }

    // 고른 것이 차례까지 expected인지다.
    bool Picked(Span<const SkeletonItemRef> expected) noexcept {
        const Span<const SkeletonItemRef> items = Skeleton().Selection().Items();
        bool same = items.Size() == expected.Size();
        for (usize index = 0; same && index < items.Size(); ++index) {
            same = items[index] == expected[index];
        }

        return same;
    }

    // --- viewport에서 고르기 ---

    // World 자리의 출력 픽셀이다.
    Vec2d PixelOf(const Vec3d& point) noexcept {
        const auto projection =
            EditorViewportProjection::Make(View().Navigation().Camera(), View().PixelSize());
        CHECK(projection.HasValue());
        return projection.HasValue() ? projection.Value().WorldToPixel(point).ValueOr(Vec2d())
                                     : Vec2d();
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // viewport의 가운데를 누른다. 답은 Answer가 준다.
    bool ClickView(bool control = false) noexcept {
        const bool held = !control || screen.Key(input::Key::LeftControl);
        const bool clicked = held && screen.Click(CenterOf(View()));
        return clicked && (!control || screen.Key(input::Key::LeftControl, false));
    }

    // 기다리는 클릭에 답한다: 누른 칸이 element다. 기다리는 것이 없으면 거짓이다.
    bool Answer(uint32 element) noexcept {
        Array<render::EditorPickRequest> requests(screen.allocator);
        if (!Viewport().CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
            return false;
        }

        Viewport().OnSceneViewDrawn();
        render::EditorPickResult result(screen.allocator);
        result.request = requests[0].request;
        result.origin = requests[0].point;
        result.size = IntVec2(1, 1);
        if (!result.instances.TryPushBack(render::RenderInstanceId{}) ||
            !result.elements.TryPushBack(element)) {
            return false;
        }

        Viewport().OnEditorPickResult(result);
        return true;
    }

    // 그린 화면을 눌러 element를 받는 클릭 하나다.
    bool Pick(uint32 element, bool control = false) noexcept {
        return Draw() && ClickView(control) && Answer(element);
    }

    // --- Skeleton Tree 탭 ---

    // 탭을 앞에 띄운다.
    bool OpenTree() noexcept {
        return window->Docks()->ActivateTab(AnimationBlendSkeletonTreeTab) && Settle() &&
               window->SkeletonTree()->Panel() != nullptr;
    }

    AnimationSkeletonTreePanel& TreePanel() noexcept {
        return *window->SkeletonTree()->Panel();
    }

    SkeletonTreeView& Tree() noexcept {
        return *TreePanel().Tree();
    }

    // 화면에 없으면 null이다.
    SkeletonTreeRowView* Row(SkeletonItemKind kind, StringView name) noexcept {
        const uint32 item = Skeleton().Model().Find(Ref(kind, name));
        return item != NoSkeletonItem ? Tree().FindRow(item) : nullptr;
    }

    // 화면의 행 이름을 위에서부터 공백으로 이은 글이다.
    bool Shows(StringView names) noexcept {
        String text(screen.allocator);
        for (usize index = 0; index < Tree().List()->RowCount(); ++index) {
            const auto* const row =
                ui::ElementCast<SkeletonTreeRowView>(Tree().List()->ChildAt(index));
            const uint32 item =
                row != nullptr ? Tree().Keys().ItemOf(row->Item().key) : NoSkeletonItem;
            if (item != NoSkeletonItem) {
                CHECK(text.IsEmpty() || text.TryAppend(" "));
                CHECK(text.TryAppend(Skeleton().Model().TextOf(item)));
            }
        }

        return text.View() == names;
    }

    // 가운데의 글이 text인지다. 빈 글이면 접혀 있어야 한다.
    bool Hints(StringView text) noexcept {
        const ui::TextLabel& hint = *TreePanel().Hint();
        return text.IsEmpty() ? hint.GetVisibility() == ui::Visibility::Collapsed
                              : hint.GetVisibility() != ui::Visibility::Collapsed &&
                                    ShowsAs(hint.BoundText(), text);
    }

    SceneViewElements out;
};

} // namespace rocks::editor::animation_preview_skeleton_test_support
