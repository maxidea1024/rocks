#pragma once

#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditDocument;

// Font 세부의 배치다(Docs/Design/Font 17.4절). 조합 글꼴은 Composite Font 탭이 고치므로 숨긴다
// (일반 배열 편집은 보조 typeface를 목록에서만 빼고 객체를 남긴다). 기본 크기가 범위 밖이면 그 행에
// 알린다. 그 알림이 달라질 때만 다시 짓는다.
//
// 사용 예:
//   layout_.Attach(document, font);
//   layouts_[0] = layout_.MakeLayout();      // 멤버 배열 — 보기가 빌려 다시 지을 때마다 읽는다
//   args.instanceLayouts = layouts_;
//
// 수명: 세부 보기가 놓일 때까지 산다(보기가 이 객체를 부른다). UI 스레드 전용이다.
class FontDetailsLayout final {
public:
    FontDetailsLayout() noexcept = default;

    FontDetailsLayout(const FontDetailsLayout&) = delete;
    FontDetailsLayout& operator=(const FontDetailsLayout&) = delete;

    // document는 Detach까지 산다.
    void Attach(const EditDocument& document, ObjectHandle font) noexcept;
    void Detach() noexcept;

    // 세부 보기에 걸 배치다(이 객체를 가리킨다).
    InspectorInstanceLayout MakeLayout() noexcept;
    // 문서가 바뀌었다. 기본 크기의 알림이 달라졌으면 다시 짓게 한다.
    void OnDocumentChanged() const noexcept;

    // 마지막으로 지을 때 기본 크기가 범위 밖이었는지다(시험).
    bool WarnsAboutSize() const noexcept {
        return warnsAboutSize_;
    }

private:
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    bool IsSizeOutOfRange() const noexcept;

    const EditDocument* document_ = nullptr;
    ObjectHandle font_{};
    InspectorRefreshRequest refresh_{};
    bool warnsAboutSize_ = false;
};

} // namespace rocks::editor
