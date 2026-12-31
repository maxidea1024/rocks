#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class CommandSet;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonViewControl;

// viewport의 본 보기 명령이다(Docs/Design/MeshEditor 17.5절 10 — UE FAnimViewportShowCommands).
// 번호가 명령 id가 되어 사용자의 단축키 파일에 남으므로 순서를 바꾸지 않고 끝(Count 앞)에 더한다.
enum class SkeletonViewCommand : uint8 {
    // 메뉴에 없다. 기본 Shift+B다.
    ShowBones,
    ShowSockets,
    ShowBoneNames,
    MultiColorBones,
    DrawAllBones,
    DrawSelectedBones,
    DrawSelectedAndParents,
    DrawSelectedAndChildren,
    DrawSelectedAndBoth,
    DrawNoBones,
    AllLocalAxes,
    SelectedLocalAxes,
    NoLocalAxes,
    Count
};

// 편집기의 명령 id 영역과 거기서 이 명령들이 쓰는 첫 번호다.
struct SkeletonViewCommandRange {
    uint64 domain = 0;
    uint64 first = 0;

    constexpr Guid Id(SkeletonViewCommand command) const noexcept {
        return {domain, first + static_cast<uint64>(command)};
    }
};

// 명령과 메뉴가 조작을 찾는 길이다. 창보다 오래 살 수 있으므로 창은 약하게 잡는다. UI 스레드
// 전용이다.
//
// 사용 예(창의 것):
//   class WindowSkeletonView final : public SkeletonViewFinder {
//       SkeletonViewControl* Find() const noexcept override {
//           const SharedPtr<Window> window = window_.Lock();
//           return window ? window->SkeletonTool() : nullptr;
//       }
//       WeakPtr<Window> window_;
//   };
class SkeletonViewFinder {
public:
    SkeletonViewFinder() noexcept = default;
    virtual ~SkeletonViewFinder() noexcept = default;

    SkeletonViewFinder(const SkeletonViewFinder&) = delete;
    SkeletonViewFinder& operator=(const SkeletonViewFinder&) = delete;

    // 창이 없거나 내용을 놓았으면 null이다.
    virtual SkeletonViewControl* Find() const noexcept = 0;
};

// 편집기의 명령 셋에 명령을 정의한다(이미 있으면 그대로다). category는 단축키 표의 묶음이다.
// 오류: 셋의 오류.
//
// 사용 예:
//   constexpr SkeletonViewCommandRange Range{.domain = MyCommandDomain, .first = 200};
//   (void)DefineSkeletonViewCommands(set, Range, category);
//   (void)MapSkeletonViewCommands(list, Range, finder);
//   AddSkeletonViewMenu(menu, list, Range, finder, allocator);   // Show 메뉴를 열 때
ROCKS_SKELETONVIEW_API Result<void>
DefineSkeletonViewCommands(ui::CommandSet& set, const SkeletonViewCommandRange& range,
                           const Text& category) noexcept;

// 목록에 동작을 넣는다. finder가 조작을 찾지 못하면 명령이 꺼진다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void>
MapSkeletonViewCommands(ui::CommandList& list, const SkeletonViewCommandRange& range,
                        const SharedPtr<const SkeletonViewFinder>& finder) noexcept;

// 지금 절에 "Bones" 하위 메뉴를 더한다. commands는 MapSkeletonViewCommands를 한 목록이고 메뉴가
// 닫힐 때까지 산다. allocator는 메뉴보다 오래 산다.
ROCKS_SKELETONVIEW_API void AddSkeletonViewMenu(ui::MenuBuilder& menu,
                                                const SharedPtr<ui::CommandList>& commands,
                                                const SkeletonViewCommandRange& range,
                                                const SharedPtr<const SkeletonViewFinder>& finder,
                                                Allocator& allocator) noexcept;

} // namespace rocks::editor
