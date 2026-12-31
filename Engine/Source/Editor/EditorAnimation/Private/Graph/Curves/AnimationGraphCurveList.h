#pragma once

#include "AnimationGraphCurveFilter.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphCurveRow;
class AnimationGraphCurveState;
struct AnimationGraphCurve;

inline constexpr float AnimationGraphCurveRowHeight = 24.0f;

// 열 머리의 열 차례다.
inline constexpr usize AnimationGraphCurveNameColumn = 0;
inline constexpr usize AnimationGraphCurveTypeColumn = 1;
inline constexpr usize AnimationGraphCurveWeightColumn = 2;
inline constexpr usize AnimationGraphCurveOverrideColumn = 3;

// Curves 탭의 목록이다(Docs/Design/AnimationGraph 27.6절): 열 머리, 여럿 고르기, 이름 찾기와
// 거르기, 값 덮기. 고른 줄의 값이나 Override를 바꾸면 고른 줄 모두가 바뀐다. 고르지 않은 줄을
// 바꾸면 그 줄만 고른다. UI 스레드 전용이다.
//
// 사용 예(탭의 내용):
//   auto list = SharedPtr<AnimationGraphCurveList>::TryMake(allocator, allocator, state, shaper,
//                                                           platform);
//   (void)list.Value()->Initialize();
//   list.Value()->Sync();   // state.Update() 뒤
class AnimationGraphCurveList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(AnimationGraphCurveList, ui::Element)

public:
    // state는 이 요소보다 오래 산다.
    AnimationGraphCurveList(Allocator& allocator, AnimationGraphCurveState& state,
                            const SharedPtr<ui::TextShaper>& shaper,
                            const ui::Platform& platform) noexcept;
    ~AnimationGraphCurveList() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;

    // 커브들의 지금 상태에 맞춘다.
    void Sync() noexcept;

    // 이름에 text가 든 커브만 보인다. 대소문자는 가리지 않고, 비면 모두다. 오류: 할당 실패. 그때
    // 찾는 글은 그대로다.
    Result<void> SetSearchText(StringView text) noexcept;
    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    void SetFilter(AnimationGraphCurveFilter filter, bool isOn) noexcept;
    bool HasFilter(AnimationGraphCurveFilter filter) const noexcept {
        return filters_[static_cast<usize>(filter)];
    }

    // --- 값 덮기(행이 부른다) ---

    // 다른 캐릭터를 따라 하거나 노드의 자세를 보이는 동안에는 거짓이다.
    bool CanOverride() const noexcept;

    // curve의 값을 바꾸기 시작한다. 바꿀 커브들과 그 앞의 값을 기억한다. EndWeight까지 이어진다.
    void BeginWeight(Name curve) noexcept;
    void ChangeWeight(float value) noexcept;
    // BeginWeight 전으로 되돌린다.
    void RevertWeight() noexcept;
    void EndWeight() noexcept;
    // curve의 Override를 켜거나 끈다. 켜면 지금 보이는 값을 그대로 덮는다.
    void SetOverridden(Name curve, bool isOverridden) noexcept;

    AnimationGraphCurveState& State() const noexcept {
        return state_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return platform_;
    }

    // 행 키의 커브다. 보이지 않는 것이면 null이다. 다음 Sync까지 유효하다.
    const AnimationGraphCurve* CurveOf(uint64 key) const noexcept;

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    // 보일 커브가 없을 때의 글이다.
    ui::TextLabel* EmptyLabel() const noexcept;
    // 배치된 행이다. 없으면 null이다.
    AnimationGraphCurveRow* FindRow(Name curve) const noexcept;

    // --- ui::Element ---

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // --- ui::TableRowSource ---

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    struct Shown {
        uint64 key = 0;
        Name curve{};
    };

    // 값을 바꾸는 커브와 그 앞의 덮은 값이다. 비어 있으면 덮지 않았다.
    struct Changed {
        Name curve{};
        Optional<float> before{};
    };

    Result<void> BuildHeader() noexcept;
    Result<void> BuildEmptyLabel() noexcept;
    bool Shows(const AnimationGraphCurve& curve) const noexcept;
    Result<void> CollectShown(Array<Shown>& out) const noexcept;
    // curve가 고른 줄이면 고른 줄 모두를, 아니면 그 줄만 고르고 그것을 out에 더한다.
    Result<void> CollectChanged(Name curve, Array<Changed>& out) noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    AnimationGraphCurveState& state_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> empty_;
    String searchText_;
    Array<Shown> shown_;
    Array<Changed> changed_;
    uint64 listed_ = 0;
    bool filters_[AnimationGraphCurveFilterCount] = {true, false, false};
};

} // namespace rocks::editor
