#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class DynamicMesh;
class Text;
class WorkerScheduler;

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
    // 켜진 도구의 아직 넘기지 않은 결과다. 편집 중인 메시 대신 그린다. null이면 편집 중인 메시를
    // 그린다. mesh는 다음 호출까지 살아 있고 바뀌지 않는다. 기본은 보이지 않는다.
    virtual void ShowPreview(const DynamicMesh* mesh) noexcept {
        (void)mesh;
    }
    // Tick이 필요한지가 바뀌었거나 화면을 다시 그려야 한다. 기본은 할 일이 없다.
    virtual void RequestUpdate() noexcept {
    }

protected:
    ~MeshToolHost() = default;
};

} // namespace rocks::editor
