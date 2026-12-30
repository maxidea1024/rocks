#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {
class Element;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// Read Only 표시 아이콘이다(자물쇠와 눈 — Engine/Content/Editor/Icons/Toolbar/ReadOnly.svg).
inline constexpr ui::VectorImageKey ReadOnlyBadgeIcon =
    ui::VectorImageKey::FromPath("Toolbar/ReadOnly");

// 에셋 창이 읽기 전용인 이유다(표시 툴팁 글을 고른다 — Docs/Design/MaterialEditor 5.7절 ME1b4
// 세부 3).
enum class ReadOnlyBadgeReason : uint8 {
    // 쓸 수 없는 콘텐츠(`/Engine` — IsEditableContentMount 거짓)다.
    Content,
    // 패키지 판정(새 타입·손상 등 — EditorPackageInfo::readOnly)이다.
    Package
};

// reason의 표시 툴팁 글이다(Content는 `/Game`으로 복사하라는 안내, Package는 저장할 수 없다는
// 안내 — 서로 다르고 비지 않는다).
Text ReadOnlyBadgeTip(ReadOnlyBadgeReason reason) noexcept;

// 읽기 전용 에셋 창 툴바 줄 끝의 Read Only 표시를 짓는다(UE FAssetEditorToolkit::
// GenerateReadOnlyToolbar — AssetEditorToolkit.cpp 1448행). 툴바 바탕 칸 안에 구분선, 좌우 여백
// 20, Foreground 바탕 둥근 테두리(반경 10) 안의 아이콘 16과 글 "Read Only"(둘 다 AccentBlack)다.
// 툴팁은 reason의 글이다(UE에는 없음 — 고칠 수 없는 이유를 보인다). 글은 makeLabel로 만들어 창의
// 언어로 풀린다.
//
// 사용 예:
//   auto badge = BuildReadOnlyBadge(allocator, makeLabel, shaper, ReadOnlyBadgeReason::Content);
//   if (badge) { (void)row->TryAddSlot(badge.Value(), ui::Auto); }
//
// 오류: shaper 없음 InvalidArgument, 레이블·툴팁·할당 실패.
Result<SharedPtr<ui::Element>> BuildReadOnlyBadge(Allocator& allocator,
                                                  const PanelLabelFactory& makeLabel,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  ReadOnlyBadgeReason reason) noexcept;

} // namespace rocks::editor
