#pragma once

#include "../EditorMaterialLog.h"
#include "MaterialPreviewChoice.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <EditorMaterial/MaterialEditorSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 머티리얼 편집기 창들이 나눠 쓰는 사용자 설정이다(Docs/Design/MaterialEditor 6.3절 7). 설정 문맥이
// 붙지 않은 동안(시험·셸 밖)은 자기 값을 쓴다.
//
// 사용 예:
//   (void)preferences.Attach(*args.preview.settings, platform::PhysicalFileSystem());
//   (void)preferences.SetPreview({.shape = MaterialPreviewShape::Cube});
//
// 스레드: UI 스레드 전용이다.
class MaterialEditorPreferences final {
public:
    MaterialEditorPreferences() noexcept = default;

    MaterialEditorPreferences(const MaterialEditorPreferences&) = delete;
    MaterialEditorPreferences& operator=(const MaterialEditorPreferences&) = delete;

    // 지금 값이다. 참조의 내용은 다음 바꾸기·설정 Sync가 바꾼다.
    const MaterialEditorSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 다음에 여는 창이 보일 도형을 바꾸고 저장한다(같으면 무동작). Mesh가 아니면 previewMesh는
    // 그대로 둔다. 오류(로그에 남는다): UserSettingsWriter::Write의 오류.
    Result<void> SetPreview(const MaterialPreviewChoice& choice) noexcept;

    // 다음에 여는 창이 편집을 바로 미리 보일지를 바꾸고 저장한다(같으면 무동작). 오류는
    // SetPreview와 같다.
    Result<void> SetLivePreview(bool isLive) noexcept;

    // 다음에 여는 창이 편집 중인 머티리얼로 보일 메시 슬롯을 바꾸고 저장한다(같으면 무동작). 오류는
    // SetPreview와 같다.
    Result<void> SetPreviewSlots(uint64 slots) noexcept;

    // 다음에 여는 창의 노드 그림이 움직일지, 편집마다 모두 다시 만들지를 바꾸고 저장한다(같으면
    // 무동작). 오류는 SetPreview와 같다.
    Result<void> SetRealtimeNodes(bool isRealtime) noexcept;
    Result<void> SetAllNodePreviews(bool showsAll) noexcept;

    // 다음에 여는 창이 관련 없는 노드를 흐리게 할지, 연결 없는 핀을 숨길지를 바꾸고
    // 저장한다(같으면 무동작). 오류는 SetPreview와 같다.
    Result<void> SetHideUnrelatedNodes(bool isHiding) noexcept;
    Result<void> SetHideUnconnectedPins(bool isHiding) noexcept;

    // 다음에 여는 인스턴스 창이 닿지 않는 파라미터도 보일지, 덮은 파라미터만 보일지를 바꾸고
    // 저장한다(같으면 무동작). 오류는 SetPreview와 같다.
    Result<void> SetShowInactiveParameters(bool isShown) noexcept;
    Result<void> SetShowOnlyOverriddenParameters(bool isOnly) noexcept;

    // 다음에 여는 평면 미리보기의 배경 종류와 경계선을 바꾸고 저장한다(12.5c절 MED57, 같으면
    // 무동작). 오류는 SetPreview와 같다.
    Result<void> SetFlatBackground(MaterialPreviewBackground background) noexcept;
    Result<void> SetFlatBorder(bool showsBorder) noexcept;

    // 오류가 있는 채 적용할 때 다시 묻지 않는다. 이번 실행 동안만 기억한다(12.4절).
    bool SkipsErrorQuestion() const noexcept {
        return skipsErrorQuestion_;
    }

    void SkipErrorQuestion() noexcept {
        skipsErrorQuestion_ = true;
    }

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    // 참·거짓 설정 하나를 바꾼다.
    Result<void> SetFlag(bool MaterialEditorSettings::* flag, StringView target,
                         bool value) noexcept;

    MaterialEditorSettings own_{};
    UserSettingsWriter writer_{LogEditorMaterial, "material editor"};
    const MaterialEditorSettings* attached_ = nullptr;
    bool skipsErrorQuestion_ = false;
};

} // namespace rocks::editor
