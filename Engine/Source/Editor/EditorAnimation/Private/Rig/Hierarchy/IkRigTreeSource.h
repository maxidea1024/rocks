#pragma once

#include "../IkRigSelection.h"
#include "IkRigTreeFacts.h"
#include "IkRigTreeNumbers.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <SkeletonView/SkeletonExtraRow.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonTreeSource.h>

namespace rocks::editor {

class IkRigMesh;
class IkRigState;

// Hierarchy 탭의 트리가 읽는 것이다(Docs/Design/IkRig 6.10절): 미리 보기 메시의 본과, 그 아래에
// 더한 목표, 목표 설정, 본 설정. 트리에서 고른 것과 창의 고른 것을 서로 맞춘다. 창이 state를 맞춘
// 뒤 프레임마다 Update를 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   auto source = SharedPtr<IkRigTreeSource>::TryMake(allocator, allocator);
//   ROCKS_RETURN_IF_ERROR(source.Value()->Start(state));
//   if (source.Value()->Update()) { ... 행의 모양을 다시 맞춘다 ... }
class IkRigTreeSource final : public SkeletonTreeSource {
public:
    explicit IkRigTreeSource(Allocator& allocator) noexcept;
    ~IkRigTreeSource() noexcept override;

    // state는 Release까지 산다. context는 설정 행의 글을 푸는 언어다. 오류: 두 번 AlreadyExists,
    // 구독의 오류.
    Result<void> Start(IkRigState& state, const TextContextSnapshot& context) noexcept;
    // 그 뒤에는 마지막 모델이 남고 아무것도 맞추지 않는다.
    void Release() noexcept;

    // rig나 고른 것이 바뀌었으면 맞춘다. 행에 보이는 것이 달라질 수 있으면 참이다. 행이 늘거나 줄면
    // 그 전에 OnModelChanged로 알린다.
    bool Update() noexcept;
    // 글의 언어를 바꾼다. 다음 Update가 행을 다시 짓는다.
    void SetContext(const TextContextSnapshot& context) noexcept;

    const IkRigTreeFacts& Facts() const noexcept {
        return facts_;
    }

    // 모델의 항목이 가리키는 것이다. 없는 번호면 빈 값이다.
    Optional<IkRigItem> ItemOf(const SkeletonItemRef& ref) const noexcept;
    Optional<IkRigItem> ItemAt(uint32 item) const noexcept;
    // 창의 것을 트리의 항목으로 바꾼다. 행이 없는 것이면 빈 값이다.
    Optional<SkeletonItemRef> RefOf(const IkRigItem& item) const noexcept;
    // 메시에 없는 본이나 빈 본에 붙어 맨 위에 놓인 목표나 본 설정인지다.
    bool IsLost(uint32 item) const noexcept;

    const SkeletonModel& Model() const noexcept override;
    SkeletonSelection& Selection() noexcept override;
    // 소켓은 보이지 않는다.
    SkeletonSocketFilter SocketFilter() const noexcept override;
    void SetSocketFilter(SkeletonSocketFilter filter) noexcept override;
    // 걸러진 부모는 행이 없고, 자손은 가장 가까운 보이는 부모 아래로 올라온다.
    SkeletonViewSettings Options() const noexcept override;
    bool CanEditOptions() const noexcept override;
    void ToggleOption(SkeletonViewFlag flag) noexcept override;
    uint64 ItemsRevision() const noexcept override;
    MulticastDelegate<void()>& OnModelChanged() noexcept override;

private:
    // 더한 행이다. 글은 푼 것이다.
    struct Row {
        explicit Row(Allocator& allocator) noexcept : text(allocator) {
        }

        uint32 number = 0;
        SkeletonItemRef parent{};
        String text;

        bool operator==(const Row& other) const noexcept;
    };

    // rig를 다시 읽은 뒤 모델을 맞춘다. 행이 달라졌으면 알린다.
    Result<void> ReadRig() noexcept;
    Result<void> MakeRows(Array<Row>& out) noexcept;
    Result<void> AddRow(Array<Row>& out, const IkRigItem& item, const SkeletonItemRef& parent,
                        const Text& text) noexcept;
    Result<void> ShowRows() noexcept;
    // 창의 고른 것을 트리에, 트리의 고른 것을 창에 적는다.
    void PullSelection() noexcept;
    void PushSelection() noexcept;

    Allocator& allocator_;
    IkRigState* state_ = nullptr;
    TextContextSnapshot context_;
    SharedPtr<const IkRigMesh> mesh_;
    SkeletonModel model_;
    SkeletonSelection picked_;
    IkRigTreeNumbers numbers_;
    IkRigTreeFacts facts_;
    Array<Row> rows_;
    MulticastDelegate<void()> changed_;
    DelegateHandle pickedHandle_{};
    uint64 itemsRevision_ = 1;
    uint64 seenRig_ = 0;
    uint64 seenSelection_ = 0;
    // 창의 고른 것을 트리에 적는 중이다.
    bool isPulling_ = false;
};

} // namespace rocks::editor
