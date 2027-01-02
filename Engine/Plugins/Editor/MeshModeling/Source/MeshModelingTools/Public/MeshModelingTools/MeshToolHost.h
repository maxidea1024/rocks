#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class DynamicMesh;
class Text;
class WorkerScheduler;
struct BoneHierarchy;

} // namespace rocks

namespace rocks::editor {

class EditorPreviewViewport;
class TransactionHistory;

// 메시 도구 세션이 도는 자리다(Docs/Design/MeshModeling 2.2절). 창이 구현한다. 세션은 이것으로만
// 에셋과 창에 닿으므로 시험은 창 없이 돈다.
//
// 수명: 세션보다 오래 산다. 셸 UI 스레드에서만 불린다.
class MeshToolHost {
public:
    // 도구의 변경이 들어갈 기록부다. 도구의 설정 객체도 이 기록부의 Registry에 만든다.
    virtual TransactionHistory& History() noexcept = 0;
    // 편집 중인 메시다. 도구는 사본을 떠서 고친다.
    virtual const DynamicMesh& Mesh() const noexcept = 0;
    // 편집 중인 메시를 mesh로 바꾸고 열린 Transaction에 되돌릴 수 있는 단계를 하나 넣는다. 실패하면
    // 아무것도 바꾸지 않는다.
    virtual Result<void> Commit(DynamicMesh&& mesh) noexcept = 0;
    // 편집 중인 메시를 에셋에 적용하고 열린 Transaction에 기록한다. 실패하면 에셋과 기록은
    // 그대로다. 까닭은 이 함수가 Error로 남긴다.
    virtual Result<void> ApplyToAsset() noexcept = 0;

    // 세부 창이 하던 편집을 끝낸다. keeps가 참이면 확정하고 거짓이면 버린다. 도구를 끝내기 바로
    // 전에 불린다. 기본은 할 일이 없다.
    virtual void SettleEdits(bool keeps) noexcept {
        (void)keeps;
    }
    // 설정 객체를 담을 객체다. 문서가 고칠 수 있는 자리여야 한다(에셋의 패키지). 기본은 없음이다.
    virtual ObjectHandle SettingsOuter() const noexcept {
        return {};
    }
    // 편집 중인 메시의 본이다. 가중치의 본 번호가 이 번호이고, 자세는 기준 자세다. 도구가 켜진
    // 동안 바뀌지 않는다. 기본은 null(본이 없음)이다.
    virtual const BoneHierarchy* Bones() const noexcept {
        return nullptr;
    }
    // 지금 본의 번호다(마지막으로 고른 것). 가중치를 가질 수 없는 것이거나 고른 것이 없으면 비었다.
    // 바뀌면 창이 MeshToolSession::NoteCurrentBone을 부른다.
    virtual Optional<uint32> CurrentBone() const noexcept {
        return {};
    }
    // 고른 본의 번호를 고른 차례로 bones에 채운다. 가중치를 가질 수 없는 것은 뺀다. 오류: 할당
    // 실패. 기본은 비운다.
    virtual Result<void> ReadSelectedBones(Array<uint32>& bones) const noexcept {
        bones.Clear();
        return Result<void>::Success();
    }
    // 지금 본을 bone으로 바꾸고 본 목록에 보인다. 기본은 할 일이 없다.
    virtual void SelectBone(uint32 bone) noexcept {
        (void)bone;
    }
    // 시스템 클립보드의 글을 읽고 쓴다. 오류: 클립보드가 없으면 NotReady(기본), 할당 실패.
    virtual Result<void> ReadClipboardText(String& text) const noexcept {
        (void)text;
        return Result<void>::Failure(ErrorCode::NotReady);
    }
    virtual Result<void> WriteClipboardText(StringView text) noexcept {
        (void)text;
        return Result<void>::Failure(ErrorCode::NotReady);
    }
    // 미리보기 viewport다. 창이 없으면 null이다.
    virtual EditorPreviewViewport* Viewport() noexcept {
        return nullptr;
    }
    // 오래 걸리는 계산을 돌릴 worker다. 세션보다 오래 돈다. 기본은 Unsupported다.
    virtual Result<WorkerScheduler*> Workers() noexcept {
        return Result<WorkerScheduler*>::Failure(ErrorCode::Unsupported);
    }
    // 도구가 사용자에게 보일 글이다. 빈 글이면 지운다. 기본은 보이지 않는다.
    virtual void ShowNotice(const Text& notice) noexcept {
        (void)notice;
    }
    // 도구가 pixel(viewport의 왼쪽 위에서 잰 논리 픽셀) 옆에 보일 짧은 글이다. 빈 글이면 지운다.
    // 기본은 보이지 않는다.
    virtual void ShowPointerText(const Text& text, const Vec2d& pixel) noexcept {
        (void)text;
        (void)pixel;
    }
    // 켜진 도구의 아직 넘기지 않은 결과다. 편집 중인 메시 대신 그린다. null이면 편집 중인 메시를
    // 그린다. mesh는 다음 호출까지 살아 있고 바뀌지 않는다. 기본은 보이지 않는다.
    virtual void ShowPreview(const DynamicMesh* mesh) noexcept {
        (void)mesh;
    }
    // 머티리얼 대신 보일 정점 색(선형)이다. 정점 번호로 찾고, 길이는 지금 보이는 메시의
    // VertexIdLimit이다. 비면 머티리얼로 돌아간다. 창이 베껴 둔다. 오류: 길이가 다르면
    // InvalidArgument, 할당 실패. 기본은 보이지 않는다.
    virtual Result<void> ShowVertexColors(Span<const LinearColor> colors) noexcept {
        (void)colors;
        return Result<void>::Success();
    }
    // 보이는 메시(ShowPreview로 준 것)에서 vertices의 기본 가중치만 바뀌었다. 창은 그 정점에만
    // 자세를 다시 입힌다. 그리기 전에 여러 번 부르면 모인다. 오류: 할당 실패. 기본은 할 일이 없다.
    virtual Result<void> NoteShownWeights(Span<const uint32> vertices) noexcept {
        (void)vertices;
        return Result<void>::Success();
    }
    // ShowVertexColors로 보이는 색에서 vertices[i]의 것을 colors[i]로 바꾼다. 오류: 보이는 색이
    // 없으면 NotReady, 길이나 번호가 맞지 않으면 InvalidArgument, 할당 실패. 기본은 할 일이 없다.
    virtual Result<void> UpdateVertexColors(Span<const uint32> vertices,
                                            Span<const LinearColor> colors) noexcept {
        (void)vertices;
        (void)colors;
        return Result<void>::Success();
    }
    // 화면에 마지막으로 그린 정점의 자리(자세를 입힌 것)다. revision 뒤에 바뀐 것만 positions(정점
    // 번호로 찾는다)에 쓰고 그 번호를 moved에 담은 뒤, 지금의 revision을 준다. revision이 0이면
    // 모두다. 오류: 아직 그리지 않았으면 NotReady, 할당 실패. 기본은 NotReady다.
    virtual Result<uint64> ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                              Array<uint32>& moved) const noexcept {
        (void)revision;
        (void)positions;
        (void)moved;
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }
    // 키를 도구가 받도록 viewport로 초점을 옮긴다. 글이나 숫자를 쓰는 중이면 옮기지 않는다. 기본은
    // 할 일이 없다.
    virtual void FocusViewport() noexcept {
    }
    // Tick이 필요한지가 바뀌었거나 화면을 다시 그려야 한다. 기본은 할 일이 없다.
    virtual void RequestUpdate() noexcept {
    }

protected:
    ~MeshToolHost() = default;
};

} // namespace rocks::editor
