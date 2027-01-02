#pragma once

#include "IkRigMesh.h"
#include "IkRigMessages.h"
#include "IkRigRecord.h"
#include "IkRigSelection.h"
#include "IkRigSnapshot.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <IkRig/IkRigBindIssue.h>
#include <IkRig/IkRigIssue.h>
#include <Localization/TextContext.h>
#include <Object/AssetId.h>

namespace rocks {

class IkRigTemplate;

} // namespace rocks

namespace rocks::editor {

// IK Rig 창 하나의 탭들이 함께 보는 상태다(Docs/Design/IkRig 6.6절): 읽어 둔 rig, 고른 것, 미리
// 보기 메시의 본, 검사의 결과. 에셋을 고치지 않는다. 고치는 일은 IkRigEdits가 한다. UI 스레드
// 전용이다.
//
// 사용 예(창이 프레임마다):
//   if (state.Update()) { ... 탭들이 state.Snapshot()을 다시 읽는다 ... }
//   if (state.Selection().Revision() != shown) { ... 세부 창의 대상을 바꾼다 ... }
class IkRigState final {
public:
    // context는 글을 푸는 언어다.
    IkRigState(Allocator& allocator, const TextContextSnapshot& context) noexcept;

    IkRigState(const IkRigState&) = delete;
    IkRigState& operator=(const IkRigState&) = delete;

    // rig를 처음 읽는다. 오류: 재료가 모자람 InvalidArgument, rig를 읽지 못함.
    Result<void> Start(const IkRigRecordArgs& args) noexcept;
    // 그 뒤의 Update는 아무 일도 하지 않는다. 읽어 둔 것은 남는다.
    void Release() noexcept;

    // 문서나 미리 보기 메시, 그 스켈레톤이 바뀌었으면 다시 읽는다. 읽었으면 참이다. 읽지 못하면
    // 앞의 것이 남고 로그에 한 번 적는다.
    bool Update() noexcept;
    // 다음 Update가 바뀐 것이 없어도 메시의 본까지 다시 읽게 한다.
    void RequestReload() noexcept {
        wantsReload_ = true;
    }

    // 다시 읽을 때마다 는다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    const IkRigSnapshot& Snapshot() const noexcept {
        return snapshot_;
    }

    IkRigSelection& Selection() noexcept {
        return selection_;
    }

    const IkRigSelection& Selection() const noexcept {
        return selection_;
    }

    IkRigMessages& Messages() noexcept {
        return messages_;
    }

    AssetId PreviewMesh() const noexcept {
        return mesh_;
    }

    // 미리 보기 메시의 본이다. 메시가 없거나 읽지 못하면 비어 있다.
    const SharedPtr<const IkRigMesh>& Mesh() const noexcept {
        return meshBones_;
    }

    // 지금 rig의 실행 사본이다. 메시가 없어도 있다. 바뀔 때마다 새 객체다.
    const SharedPtr<const IkRigTemplate>& Template() const noexcept {
        return template_;
    }

    // ValidateIkRig가 찾은 것과, 메시에 연결하지 못한 것이다.
    Span<const IkRigIssue> Issues() const noexcept {
        return issues_.View();
    }

    Span<const IkRigBindIssue> BindIssues() const noexcept {
        return bindIssues_.View();
    }

    // rig를 고칠 수 있는지다. 엔진의 에셋처럼 읽기만 하는 것이면 거짓이다.
    bool CanEdit() const noexcept;

    const IkRigRecordArgs& Args() const noexcept {
        return args_;
    }

private:
    // 메시와 스켈레톤이 바뀌었는지 보는 값이다. 셋 가운데 하나가 다르면 본을 다시 읽는다.
    struct MeshStamp {
        uint64 index = 0;
        uint64 mesh = 0;
        uint64 skeleton = 0;

        bool operator==(const MeshStamp&) const noexcept = default;
    };

    MeshStamp StampOfMesh() const noexcept;
    Result<void> Read() noexcept;
    void ReadMesh(AssetId mesh) noexcept;
    // 메시에 연결해 보고 쉬는 솔버와 없는 본을 모은다.
    Result<void> Check(Array<IkRigIssue>& issues, Array<IkRigBindIssue>& bindIssues) noexcept;
    void Reveal(const IkRigMessageTarget& target) noexcept;

    Allocator& allocator_;
    IkRigRecordArgs args_{};
    IkRigSnapshot snapshot_;
    IkRigSelection selection_;
    IkRigMessages messages_;
    Array<IkRigIssue> issues_;
    Array<IkRigBindIssue> bindIssues_;
    SharedPtr<const IkRigTemplate> template_;
    SharedPtr<const IkRigMesh> meshBones_;
    AssetId mesh_{};
    // 마지막으로 읽은 문서의 번호다.
    uint64 seen_ = 0;
    uint64 revision_ = 0;
    // 마지막으로 적은 오류다. 같은 오류를 프레임마다 적지 않는다.
    ErrorCode problem_ = ErrorCode::None;
    MeshStamp meshStamp_;
    bool isMeshRead_ = false;
    bool wantsReload_ = false;
};

} // namespace rocks::editor
