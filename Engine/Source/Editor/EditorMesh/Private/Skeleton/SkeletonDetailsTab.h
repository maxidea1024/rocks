#pragma once

#include "../Curves/CurveInfoEdits.h"
#include "../Curves/CurveInfoState.h"
#include "SkeletonBonePose.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonPoseSource.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class Element;
class Overlay;

} // namespace rocks::ui

namespace rocks::editor {

class CurveDetailsPanel;
class SkeletonBoneDetailsPanel;
class SkeletonDetailsPanel;

// 스킨 메시 창의 Details 탭이다(Docs/Design/MeshEditor 17.8절 1, 17.11절 MX9g2 7, 17.13절 3):
// 본·소켓과 커브 가운데 마지막에 고른 쪽의 값을 보인다. 소켓을 하나라도 골랐으면 소켓, 아니면 본의
// 값이다. 탭을 처음 놓을 때 내용을 만들고, 탭을 닫아도 창이 살아
// 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. 소유 스레드 전용이다.
//
// 사용 예(탭 생성기):
//   auto content = tab->Content();
class SkeletonDetailsTab final {
public:
    struct StartArgs {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonEditing> editing{};
        // 본에 더한 자세와 미리보기의 자세를 읽는 것이다. 하나라도 없으면 본의 값을 보이지 않는다.
        SharedPtr<SkeletonBonePose> bones{};
        SharedPtr<SkeletonPoseSource> poseSource{};
        // 커브다. 하나라도 없으면 커브의 값을 보이지 않는다.
        SharedPtr<CurveInfoState> curves{};
        SharedPtr<CurveInfoEdits> curveEdits{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit SkeletonDetailsTab(Allocator& allocator) noexcept;
    ~SkeletonDetailsTab() noexcept;

    SkeletonDetailsTab(const SkeletonDetailsTab&) = delete;
    SkeletonDetailsTab& operator=(const SkeletonDetailsTab&) = delete;

    // 이때부터 고르는 것을 듣는다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 구독의
    // 오류.
    Result<void> Start(StartArgs&& args) noexcept;
    // 내용이 상태와 편집을 그만 듣게 한다. 그것들은 준 쪽이 놓는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 미리보기가 새 자세를 그린다. 본의 값을 다시 읽는다.
    void ShowPose() noexcept;

    // 만든 내용이다(아직 없으면 null). 자세나 커브가 없으면 그 패널은 언제나 null이다.
    SkeletonDetailsPanel* Panel() const noexcept;
    SkeletonBoneDetailsPanel* BonePanel() const noexcept;
    CurveDetailsPanel* CurvePanel() const noexcept;

    // 마지막에 고른 것이 커브인지다.
    bool ShowsCurves() const noexcept {
        return showsCurves_;
    }

private:
    bool HasCurves() const noexcept {
        return args_.curves && args_.curveEdits;
    }

    bool HasBones() const noexcept {
        return args_.bones && args_.poseSource;
    }

    Result<void> Listen() noexcept;
    void StopListening() noexcept;
    void HandleSkeletonPicked() noexcept;
    void HandleCurvesPicked() noexcept;
    Result<void> Build() noexcept;
    // 마지막에 고른 쪽의 패널만 보인다. 본과 소켓을 고르는 것과 모델이 바뀔 때도 부른다.
    void ShowActive() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 패널들을 겹쳐 놓은 자리다.
    SharedPtr<ui::Overlay> root_;
    SharedPtr<SkeletonDetailsPanel> panel_;
    SharedPtr<SkeletonBoneDetailsPanel> bonePanel_;
    SharedPtr<CurveDetailsPanel> curvePanel_;
    bool started_ = false;
    bool showsCurves_ = false;
};

} // namespace rocks::editor
