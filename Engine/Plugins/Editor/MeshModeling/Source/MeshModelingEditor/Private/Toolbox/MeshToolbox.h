#pragma once

#include "FrameRefresh.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HorizontalStack;
class NoticeBox;
class TextLabel;
class TextShaper;
class VerticalStack;
class WrapStack;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorView;
class EditSkinWeightsLayout;
class MeshToolAssetPanel;
struct SkeletalMeshModelingLink;

// 스킨 메시 편집기의 Toolbox 탭이다(Docs/Design/MeshModeling 4.2절 — UE FToolkitBuilder). 왼쪽에
// 묶음의 세로 줄이 있고, 그 오른쪽에 위부터 고른 묶음의 도구, 켜진 도구의 이름과 알림, 설정, 에셋
// 편집 설정이 있다. 도구가 꺼져 있으면 안내 글만 보인다. 알림은 다음 프레임에 모아서 맞춘다. UI
// 스레드 전용이다.
//
// 수명: Release 뒤에는 트리에 두어도 된다(꺼진 빈 화면이다).
class MeshToolbox final : public ui::Element {
    ROCKS_UI_ELEMENT(MeshToolbox, ui::Element)

public:
    struct Args {
        const InspectorValueEditors* editors = nullptr;
        const InspectorClassLayouts* layouts = nullptr;
        // 이 요소의 코드 lease다. 탭이 확장보다 오래 쥘 수 있다.
        ModuleLease lease{};
    };

    MeshToolbox(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                SharedPtr<SkeletalMeshModelingLink> link) noexcept;
    ~MeshToolbox() noexcept override;

    // 한 번만 부른다. 오류: 셰이퍼나 editors가 없음 InvalidArgument, 두 번째 AlreadyExists, 요소
    // 만들기의 오류.
    Result<void> Initialize(const Args& args) noexcept;
    // 문서를 놓고 화면을 끈다. 문서가 사라지기 전에 부른다. 여러 번 불러도 된다.
    void Release() noexcept;

    void ScheduleRefresh() noexcept {
        refresh_.Schedule();
    }
    // 미룬 맞춤을 지금 한다(시험).
    void FlushPending() noexcept {
        refresh_.Flush();
    }

    void OnGroupChanged() noexcept;
    // 도구가 켜지면 에셋 편집 설정을 접고, 끝나면 펴고 설정 객체를 놓는다.
    void OnToolActiveChanged(bool active) noexcept;
    // 도구 단추를 바로 모두 뺀다(등록이 사라지기 전).
    void DropTools() noexcept;
    // 설정에서 하던 편집을 끝낸다. keeps가 참이면 쓰던 글을 확정한다. 끌던 값은 시작 값으로
    // 돌아간다.
    void SettleSettings(bool keeps) noexcept;

    // --- 시험용
    ui::VerticalStack* Groups() const noexcept {
        return groups_.Get();
    }
    ui::WrapStack* Tools() const noexcept {
        return tools_.Get();
    }
    ui::TextLabel* ToolName() const noexcept {
        return toolName_.Get();
    }
    ui::NoticeBox* Notice() const noexcept {
        return notice_.Get();
    }
    InspectorView* Settings() const noexcept {
        return settings_.Get();
    }
    EditSkinWeightsLayout* SkinWeights() const noexcept {
        return skinWeights_.Get();
    }
    MeshToolAssetPanel* AssetPanel() const noexcept {
        return assetPanel_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts(const Args& args) noexcept;
    Result<void> BuildMain() noexcept;
    Result<void> BuildRoot() noexcept;
    Result<void> RebuildButtons() noexcept;
    Result<void> AddGroup(StringView group) noexcept;
    Result<void> AddTools(StringView group) noexcept;
    void Refresh() noexcept;
    Result<void> ShowTool() noexcept;
    Result<void> ShowSettings(ObjectHandle settings) noexcept;

    // 요소의 코드다. 맨 먼저 선언해 나머지가 부서진 뒤에 놓는다.
    ModuleLease lease_{};
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SkeletalMeshModelingLink> link_;
    SharedPtr<ui::HorizontalStack> root_;
    SharedPtr<ui::TextLabel> off_;
    SharedPtr<ui::VerticalStack> groups_;
    SharedPtr<ui::VerticalStack> main_;
    SharedPtr<ui::WrapStack> tools_;
    SharedPtr<ui::Element> titleBar_;
    SharedPtr<ui::TextLabel> toolName_;
    SharedPtr<ui::NoticeBox> notice_;
    // settings_가 빌려 쓰므로 그보다 먼저 선언한다.
    UniquePtr<EditSkinWeightsLayout> skinWeights_;
    InspectorInstanceLayout layouts_[1]{};
    SharedPtr<InspectorView> settings_;
    SharedPtr<MeshToolAssetPanel> assetPanel_;
    ObjectHandle shownSettings_{};
    bool buttonsStale_ = true;
    FrameRefresh refresh_;
};

} // namespace rocks::editor
