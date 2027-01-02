#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonModel.h>

namespace rocks::editor {

// 트리에 보일 본이다(UE EBoneFilter).
enum class SkeletonBoneFilter : uint8 {
    All,
    // 메시에 있는 본이다.
    Mesh,
    // 지금 그리는 LOD가 평가하는 본이다.
    Lod,
    // 지금 그리는 LOD에서 가중치가 있는 본이다.
    Weighted,
    None
};

// 트리에 보일 소켓이다(UE ESocketFilter).
enum class SkeletonSocketFilter : uint8 {
    // 메시 소켓과, 같은 이름의 메시 소켓이 없는 스켈레톤 소켓이다.
    Active,
    Mesh,
    Skeleton,
    All,
    None
};

// 소켓 item이 거르기에 맞는지다. 탭과 viewport가 같은 소켓을 보인다.
ROCKS_SKELETONVIEW_API bool PassesSocketFilter(const SkeletonItem& item,
                                               SkeletonSocketFilter filter) noexcept;

// 거른 뒤 항목의 상태다. 뒤의 것이 더 잘 보인다(UE ESkeletonTreeFilterResult).
enum class SkeletonItemMatch : uint8 {
    Hidden,
    // 자손이 보여서 자리만 지킨다.
    Descendant,
    Shown,
    // 찾는 글이 이름에 있다.
    Highlighted
};

// Skeleton 트리에서 거르기를 지난 항목과 그 계층이다(Docs/Design/MeshEditor 17.4절 4–5, UE
// FSkeletonTreeBuilder::Filter). 모델을 붙들지 않으므로 모델이 바뀌면 다시 Apply한다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   SkeletonTreeFilter filter(allocator);
//   ROCKS_RETURN_IF_ERROR(filter.Apply(model, {.text = "arm", .hideParents = true}));
//   for (const uint32 item : filter.Roots()) { ... filter.ChildrenOf(item) ... }
class ROCKS_SKELETONVIEW_API SkeletonTreeFilter final {
public:
    struct Options {
        // 이름에 들어 있어야 할 글이다(ASCII 대소문자 무시, 양끝 공백은 뺀다). 비면 모두 맞는다.
        StringView text{};
        SkeletonBoneFilter bones = SkeletonBoneFilter::All;
        SkeletonSocketFilter sockets = SkeletonSocketFilter::Active;
        // 찾는 글이 있을 때 맞은 항목을 깊이 없이 늘어놓는다.
        bool flatten = false;
        // 자손만 보이는 항목을 빼고 그 자손을 끌어올린다.
        bool hideParents = false;
        // 스켈레톤에 있는 본만 맞는다. 가상 본과 메시에만 있는 본은 맞지 않는다.
        bool skeletonBonesOnly = false;
        // 본만 맞는다. 메시에만 있는 본도 맞고, 가상 본, 소켓, 더한 행은 맞지 않는다.
        bool bonesOnly = false;
        // 항목마다 참이면 맞지 않는다. 항목 수보다 짧으면 나머지는 모두 거짓이다. 위의 거르기에
        // 더한다.
        Span<const bool> hidden{};
        // 항목마다 찾는 글에 맞는지다. 비면 글을 항목의 이름에서 찾는다. 항목 수보다 짧으면
        // 나머지는 맞지 않는다. text가 비면 쓰지 않는다.
        Span<const bool> found{};
    };

    explicit SkeletonTreeFilter(Allocator& allocator) noexcept
        : matches_(allocator), parents_(allocator), children_(allocator), childBegin_(allocator) {
    }

    SkeletonTreeFilter(const SkeletonTreeFilter&) = delete;
    SkeletonTreeFilter& operator=(const SkeletonTreeFilter&) = delete;

    // 오류: 할당 실패. 그때는 아무 항목도 보이지 않는다.
    Result<void> Apply(const SkeletonModel& model, const Options& options) noexcept;

    SkeletonItemMatch MatchOf(uint32 item) const noexcept {
        return item < matches_.Size() ? matches_[item] : SkeletonItemMatch::Hidden;
    }

    // 트리에 행이 있는 항목인지다.
    bool IsVisible(uint32 item) const noexcept {
        return item < parents_.Size() && parents_[item] != HiddenParent;
    }

    Span<const uint32> Roots() const noexcept;
    Span<const uint32> ChildrenOf(uint32 item) const noexcept;

    // 트리에서 바로 위에 있는 항목이다(뿌리이거나 보이지 않으면 NoSkeletonItem).
    uint32 ParentOf(uint32 item) const noexcept;

private:
    // parents_에서 행이 없음을 뜻한다. 뿌리는 항목 수다.
    static constexpr uint32 HiddenParent = NoSkeletonItem;

    void Clear() noexcept;

    Array<SkeletonItemMatch> matches_;
    Array<uint32> parents_;
    // 자식 번호를 부모 차례로 이은 것이다. 끝 묶음(부모 번호 = 항목 수)이 뿌리다.
    Array<uint32> children_;
    Array<uint32> childBegin_;
};

} // namespace rocks::editor
