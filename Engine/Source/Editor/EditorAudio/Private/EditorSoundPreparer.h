#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::editor {

// 준비가 실패한 단계다(알림 글을 고른다).
enum class EditorSoundProblem : uint8 {
    None,
    // 패키지를 열거나 읽지 못했다.
    Load,
    // 어떤 패키지에 미해결 import가 있다. 빠진 채로 재생하면 원래 소리로 착각한다.
    MissingReference,
    // 그래프 문서에 오류가 있다(message = 진단 첫 줄).
    GraphErrors,
    // 대사 한 줄에 음성이 하나도 없다.
    NoVoice,
    // 사운드가 아닌 에셋이다.
    NotSound
};

// 실패 하나다. asset은 문제가 난 에셋(대상 사운드이거나 그것이 쓰는 에셋)이다.
struct EditorSoundFailure {
    explicit EditorSoundFailure(Allocator& allocator) noexcept : message(allocator) {
    }

    EditorSoundProblem problem = EditorSoundProblem::None;
    ErrorCode error = ErrorCode::None;
    AssetId asset{};
    String message;
};

// 에디터 패키지에서 재생 스냅숏을 만든다(Docs/Design/AudioSystem 3.60.5절). 저장하지 않은 편집까지
// 메모리의 지금 상태를 쓴다. 이번에 연 패키지는 돌려주기 전에 닫는다. 스냅숏은 패키지와 따로 산다.
// 원래 열려 있던 패키지는 준비 전과 같다(그래프의 참조 배열은 잠깐 맞췄다가 되돌린다).
//
// 마지막 스냅숏 하나를 쥔다. 닿은 패키지가 그대로면 다시 읽지 않고 그것을 준다(긴 음악을 거듭
// 들을 때 원본을 다시 풀지 않는다).
//
// 사용 예:
//   EditorSoundPreparer preparer(allocator);
//   EditorSoundFailure failure(allocator);
//   auto sound = preparer.Prepare(session.Packages(), clickId, failure);
//   if (!sound) { /* failure.problem·asset·message로 알린다 */ }
//
// 수명: 쥔 스냅숏은 Release나 소멸 때 놓는다. 패키지 집합이 바뀌기(프로젝트 바꾸기) 전에
// Release를 부른다. 집합의 소유 스레드 전용이다.
class EditorSoundPreparer final {
public:
    explicit EditorSoundPreparer(Allocator& allocator) noexcept;
    ~EditorSoundPreparer() noexcept;

    EditorSoundPreparer(const EditorSoundPreparer&) = delete;
    EditorSoundPreparer& operator=(const EditorSoundPreparer&) = delete;

    // sound(SoundClip·SoundGraph 등 SoundSource이거나 DialogueLine)의 재생 스냅숏이다. 실패마다
    // failure를 채운다. 오류: 미해결 import·그래프 오류 InvalidArgument, 음성 없음 NotFound, 사운드
    // 아님 TypeMismatch, 열린 그래프의 배열을 되돌리지 못함(할당 실패 등 — 연 패키지가 남는다), 그
    // 밖은 열기·읽기·스냅숏·닫기의 오류.
    Result<SoundSourceRef> Prepare(EditorPackageSet& packages, AssetId sound,
                                   EditorSoundFailure& failure) noexcept;

    // 쥔 스냅숏과 노드 목록을 놓는다.
    void Release() noexcept;

private:
    // 스냅숏을 만들 때 잠깐 열어 읽은 패키지 하나와 그 파일의 지문이다.
    struct Stamp {
        AssetId id{};
        PackageFingerprint fingerprint{};
    };

    // 배열을 잠깐 바꾼 열린 그래프 하나와 앞 배열이다.
    struct BorrowedGraph;

    bool IsCurrent(const EditorPackageSet& packages, AssetId sound) const noexcept;
    Result<SoundSourceRef> PrepareOpened(EditorPackageSet& packages, AssetId sound,
                                         Span<const AssetId> before,
                                         EditorSoundFailure& failure) noexcept;
    // asset이 SoundGraph면 참조 배열을 지금 문서에 맞춘다(3.60a.3절). 원래 열려 있던 그래프의
    // 배열이 바뀌면 앞 내용을 borrowed_에 적는다(RestoreGraphs가 되돌린다).
    Result<void> SyncGraph(EditorPackageSet& packages, AssetId id, Span<const AssetId> before,
                           EditorSoundFailure& failure) noexcept;
    // 빌려 쓴 그래프의 배열을 되돌린다. 원래 열려 있던 그래프가 곧 닫을 패키지를 가리키지 않게
    // 한다. 하나라도 되돌리지 못하면 그 오류다(나머지는 되돌린다).
    Result<void> RestoreGraphs(EditorPackageSet& packages) noexcept;
    // 닿은 패키지의 지문을 적는다. 원래 열려 있던 것이 하나라도 있으면 비운다(다음에 다시 만든다).
    // 끄는 중인 값은 편집 세대를 올리지 않아 열린 패키지가 그대로인지 알 수 없다.
    void KeepStamps(const EditorPackageSet& packages, Span<const AssetId> reached,
                    Span<const AssetId> before) noexcept;
    Result<const soundgraph::SoundGraphNodeRegistry*> NodesFor(NamePool& names) noexcept;

    Allocator& allocator_;
    const EditorPackageSet* packages_ = nullptr;
    AssetId sound_{};
    SoundSourceRef playable_;
    Array<Stamp> stamps_;
    // 준비하는 동안만 찬다.
    Array<UniquePtr<BorrowedGraph>> borrowed_;
    UniquePtr<soundgraph::SoundGraphNodeRegistry> nodes_;
    NamePool* nodesNames_ = nullptr;
};

} // namespace rocks::editor
