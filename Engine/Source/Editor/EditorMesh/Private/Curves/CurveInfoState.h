#pragma once

#include "CurveInfoItem.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditDocument;

// 메시나 스켈레톤 하나의 커브 정보와 고른 커브다(Docs/Design/MeshEditor 17.11절 MX9g2). 커브는 이름
// 차례(대소문자 무시)이고, 이름이 겹치면 앞의 것만 보인다. 문서가 바뀌면 다시 읽고, 없어진 커브는
// 고른 것에서 빠진다. 고르기는 실행 취소 대상이 아니다. 소유 스레드 전용이다.
//
// 에셋을 읽지 못하면 목록을 비우고 Warning을 남긴다. 다시 읽을 때까지 되풀이하지 않는다.
//
// 사용 예:
//   auto state = SharedPtr<CurveInfoState>::TryMake(allocator, allocator);
//   state.Value()->Start({.document = document, .owner = mesh});
//   state.Value()->OnCurvesChanged().TryAddRaw(this, &List::Sync);
//   state.Value()->SelectOne(smile);
class CurveInfoState final : private DocumentListener {
public:
    // document는 Release까지 산다. owner는 그 문서의 SkeletalMesh나 Skeleton이다.
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle owner{};
    };

    explicit CurveInfoState(Allocator& allocator) noexcept;
    ~CurveInfoState() noexcept;

    CurveInfoState(const CurveInfoState&) = delete;
    CurveInfoState& operator=(const CurveInfoState&) = delete;

    // 에셋을 읽고 듣기 시작한다. 읽지 못해도 시작하고 목록이 비어 있다. 오류: 재료가 모자라거나
    // owner가 document의 것이 아님 InvalidArgument, 두 번 AlreadyExists, 구독의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 목록은 마지막 값으로 남는다.
    void Release() noexcept;

    // 다음 바뀜까지 산다.
    Span<const CurveInfoItem> Curves() const noexcept {
        return curves_.View();
    }

    // 없으면 null이다. 다음 바뀜까지 산다.
    const CurveInfoItem* Find(Name curve) const noexcept;

    // 커브나 그 값이 달라질 때마다 부른다. 없어진 커브가 고른 것에서 빠진 것도 이것으로 알린다.
    MulticastDelegate<void()>& OnCurvesChanged() noexcept {
        return curvesChanged_;
    }

    // ---- 고르기 ----

    // 고른 차례다. 다음 바뀜까지 산다.
    Span<const Name> Selected() const noexcept {
        return selected_.View();
    }

    bool IsSelected(Name curve) const noexcept;
    // 고른 것을 curves로 바꾼다. 겹치지 않아야 한다. 없는 커브는 뺀다.
    void Select(Array<Name>&& curves) noexcept;
    // 오류: 할당 실패(그대로다).
    Result<void> SelectOne(Name curve) noexcept;

    // 고를 때마다 부른다. 같은 것을 다시 골라도 부른다: Details는 마지막에 고른 것을 보인다.
    MulticastDelegate<void()>& OnPicked() noexcept {
        return picked_;
    }

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    Result<void> Read(Array<CurveInfoItem>& out) const noexcept;
    void Refresh() noexcept;
    // 없는 커브를 빼고, 남은 이름을 에셋의 대소문자로 맞춘다.
    void KeepKnown(Array<Name>& names) const noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    ObjectHandle owner_{};
    Array<CurveInfoItem> curves_;
    Array<Name> selected_;
    bool readFailed_ = false;
    MulticastDelegate<void()> curvesChanged_;
    MulticastDelegate<void()> picked_;
};

} // namespace rocks::editor
