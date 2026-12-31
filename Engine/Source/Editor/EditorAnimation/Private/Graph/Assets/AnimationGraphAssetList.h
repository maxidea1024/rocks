#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;
class ShellAssetBrowsing;

// AnimationGraphAssetList의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphAssetListArgs {
    // 선택기를 만들 수 있어야 한다(CanMakeAssetPicker).
    ShellAssetBrowsing* browsing = nullptr;
    EditorAssetSession* assets = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    // 창의 그래프다. 목록에서 뺀다.
    AssetId asset{};
    ObjectHandle object{};
    // 두 번 누른 에셋을 연다.
    Delegate<void(AssetId)> open{};
};

// 그래프 창의 Asset Browser 탭이다(Docs/Design/AnimationGraph 27.3절). 그래프와 스켈레톤이 같은
// 클립, 블렌드, 컴포지션, 그래프를 보이고, 캔버스로 끌 수 있다. 목록은 탭을 처음 열 때 만든다.
//
// 사용 예:
//   auto started = list->Start({.browsing = browsing, ...});
//   if (started) { started = list->AddTab(*docks); }
//   list->Update(*docks);   // 셸 프레임마다
//
// 수명: SharedPtr로 만든다. 탭 생성기는 약하게 본다. Stop 뒤의 목록은 비어 있고 탭은 열리지 않는다.
// UI 스레드 전용이다.
class AnimationGraphAssetList final : public EnableSharedFromThis<AnimationGraphAssetList> {
public:
    AnimationGraphAssetList() noexcept = default;

    AnimationGraphAssetList(const AnimationGraphAssetList&) = delete;
    AnimationGraphAssetList& operator=(const AnimationGraphAssetList&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 이미 시작함 AlreadyExists.
    Result<void> Start(AnimationGraphAssetListArgs&& args) noexcept;
    void Stop() noexcept;

    // 탭을 등록한다. 자리는 부르는 쪽이 정한다. 오류: 시작하지 않음 NotReady, 등록의 오류.
    Result<void> AddTab(ui::DockManager& docks) noexcept;

    // 색인이나 그래프의 스켈레톤이 바뀌었으면 다시 거른다. 탭이 가려져 있으면 보일 때까지 미룬다.
    void Update(const ui::DockManager& docks) noexcept;

    // Update가 할 일이 있는지다.
    bool NeedsUpdate(const ui::DockManager& docks) const noexcept;

private:
    // 처음 부를 때 만든다. 실패하면 다음에 열 때 다시 한다.
    Result<SharedPtr<ui::Element>> Content() noexcept;
    bool Shows(AssetId asset) const noexcept;

    AnimationGraphAssetListArgs args_{};
    SharedPtr<ui::Element> content_;
    Delegate<void()> refresh_;
    // 마지막으로 거른 때의 색인 세대와 그래프의 스켈레톤이다.
    uint64 listedIndex_ = 0;
    AssetId listedSkeleton_{};
};

} // namespace rocks::editor
