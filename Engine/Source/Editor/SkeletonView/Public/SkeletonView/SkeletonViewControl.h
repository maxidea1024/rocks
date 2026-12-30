#pragma once

#include <Core/Memory/SharedPtr.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class BoneDrawSizeControl;
struct SkeletonViewSettings;

// viewport의 Bones 메뉴와 그 단축키가 부르는 조작이다(Docs/Design/AnimationGraph 23.8.1절). 메시
// 편집기의 도구와 애니메이션 미리 보기의 도구가 구현한다. 소켓과 본 이름을 보일지는 창의 값이고,
// 나머지는 사용자 설정이라 다른 창에도 보인다. UI 스레드 전용이다.
//
// 사용 예:
//   if (control.CanEditOptions()) { control.SetBoneDrawMode(BoneDrawMode::All); }
class SkeletonViewControl {
public:
    SkeletonViewControl() noexcept = default;
    virtual ~SkeletonViewControl() noexcept = default;

    SkeletonViewControl(const SkeletonViewControl&) = delete;
    SkeletonViewControl& operator=(const SkeletonViewControl&) = delete;

    // --- 창의 값 ---
    virtual bool AreSocketsShown() const noexcept = 0;
    virtual void SetSocketsShown(bool shown) noexcept = 0;
    virtual bool AreBoneNamesShown() const noexcept = 0;
    virtual void SetBoneNamesShown(bool shown) noexcept = 0;

    // --- 사용자 설정 ---
    virtual SkeletonViewSettings Options() const noexcept = 0;
    // 설정에 쓸 수 있는지다.
    virtual bool CanEditOptions() const noexcept = 0;
    // 쓰지 못한 까닭은 구현이 로그로 남긴다.
    virtual void SetBoneDrawMode(BoneDrawMode mode) noexcept = 0;
    virtual void SetLocalAxesMode(LocalAxesMode mode) noexcept = 0;
    virtual void ToggleMultiColorBones() noexcept = 0;

    // --- 메시의 값 ---
    virtual BoneDrawSizeControl& BoneSize() noexcept = 0;

    // 메뉴의 숫자 칸을 짓는 데 쓴다.
    virtual const SharedPtr<ui::TextShaper>& Shaper() const noexcept = 0;
};

} // namespace rocks::editor
