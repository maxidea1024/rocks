#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::editor {

class SettingsSectionEditing;

// 고른 미리보기 프로필 하나만 보이는 Inspector 배치다(Docs/Design/MeshEditor 13.7절 3·8): 설정
// 대리 객체의 필드를 숨기고, 프로필 필드마다 `value.profiles[n].{필드}` 경로 행을 그 필드의 범주에
// 둔다. 번호는 짓는 때의 값에서 읽는다(목록이 바뀐 직후 옛 번호로 짓지 않는다). editing은 보기가
// 대상을 놓을 때까지, 이 객체는 Inspector 보기보다 오래 산다. UI 스레드 전용이다.
class PreviewProfileLayout {
public:
    PreviewProfileLayout(Allocator& allocator, SettingsSectionEditing& editing) noexcept
        : allocator_(allocator), editing_(editing), layouts_{MakeLayout()} {
    }

    PreviewProfileLayout(const PreviewProfileLayout&) = delete;
    PreviewProfileLayout& operator=(const PreviewProfileLayout&) = delete;

    // 고른 프로필 번호를 알린다. 지난번과 다르면 보기를 다시 짓게 한다.
    void NoteProfile(usize index) noexcept;

    // Inspector 보기에 걸 배치 목록이다. 보기가 빌리므로 이 객체가 들고 있다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return layouts_;
    }

private:
    InspectorInstanceLayout MakeLayout() noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;

    Allocator& allocator_;
    SettingsSectionEditing& editing_;
    usize noted_ = 0;
    InspectorRefreshRequest refresh_{};
    InspectorInstanceLayout layouts_[1];
};

} // namespace rocks::editor
