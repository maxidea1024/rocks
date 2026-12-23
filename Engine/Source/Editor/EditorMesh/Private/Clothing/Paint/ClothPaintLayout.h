#pragma once

#include "ClothPaintTool.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class Button;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class ClothingState;
class ClothPaintMode;
class SettingsSectionEditing;

// 천 칠하기 설정의 Inspector 배치다(Docs/Design/MeshEditor 14.6절 4 — UE
// FClothPaintSettingsCustomization·FSmoothToolCustomization): 도구 콤보, 설정 필드, 고른 도구의
// 칸만 있는 Tool Settings, Smooth의 "Smooth Mesh" 단추. editing·state·mode는 보기가 대상을 놓을
// 때까지, 이 객체는 Inspector 보기보다 오래 산다. UI 스레드 전용이다.
class ClothPaintLayout {
public:
    ClothPaintLayout(SettingsSectionEditing& editing, SharedPtr<ClothingState> state,
                     ClothPaintMode& mode) noexcept;

    ClothPaintLayout(const ClothPaintLayout&) = delete;
    ClothPaintLayout& operator=(const ClothPaintLayout&) = delete;

    // 도구가 바뀌었으면 보기를 다시 짓게 하고, 단추를 고른 마스크에 맞춘다.
    void Sync() noexcept;

    // "Smooth Mesh"다: 고른 마스크의 모든 정점을 지금 세기로 한 번 고르게 한다. 고른 마스크가
    // 없거나 고칠 수 없으면 거짓이다. 실패는 ClothEditing이 알린다.
    bool SmoothMesh() noexcept;
    bool CanSmoothMesh() const noexcept;

    // "Smooth Mesh"가 메시를 고쳤을 때의 설정 문서 revision이다(고친 적이 없으면 빈 값). 그 뒤
    // 설정을 고치지 않았으면 실행 취소는 메시 몫이다.
    Optional<uint64> SmoothedAt() const noexcept {
        return smoothedAt_;
    }

    // Inspector 보기에 걸 배치 목록이다. 보기가 빌리므로 이 객체가 들고 있다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return layouts_;
    }

    // 지금 화면의 단추다(시험 — Smooth가 아니거나 아직 그리지 않았으면 null).
    SharedPtr<ui::Button> SmoothButton() const noexcept {
        return smoothButton_.Lock();
    }

private:
    InspectorInstanceLayout MakeLayout() noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddToolRow(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSmoothMeshRow(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeToolCombo(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeSmoothMeshButton(Allocator& allocator) noexcept;

    SettingsSectionEditing& editing_;
    SharedPtr<ClothingState> state_;
    ClothPaintMode& mode_;
    ClothPaintTool shownTool_ = ClothPaintTool::Brush;
    InspectorRefreshRequest refresh_{};
    // 짓기마다 다시 받는 행 재료다.
    InspectorRowUi rowUi_{};
    WeakPtr<ui::Button> smoothButton_;
    Optional<uint64> smoothedAt_{};
    InspectorInstanceLayout layouts_[1];
};

// field(ClothPaintSettings의 필드 도구 이름)가 tool을 골랐을 때 보이는지다. 도구에 딸리지 않은
// 필드는 늘 보인다.
bool IsClothPaintFieldShown(StringView field, ClothPaintTool tool) noexcept;

} // namespace rocks::editor
