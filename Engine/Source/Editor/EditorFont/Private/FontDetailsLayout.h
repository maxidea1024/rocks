#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Font/FontEnums.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;

// Font 세부의 배치다(Docs/Design/Font 17.4·17.6절). 조합 글꼴은 Composite Font 탭이 고치므로 숨긴다
// (일반 배열 편집은 보조 typeface를 목록에서만 빼고 객체를 남긴다). Font Type은 고르면 값을 쓰지
// 않고 바꾸기를 청한다: 묻고 구워야 하기 때문이다. 바뀌기 전까지 행은 지금 종류를 보인다. 기본
// 크기와 Prebaked의 배율이 범위 밖이면 그 행에 알린다. 보일 것이 달라질 때만 다시 짓는다.
//
// 사용 예:
//   layout_.Attach(document, font, Delegate<void(FontCacheType)>::CreateWeak(
//                                      SharedFromThis(), &FontEditorWindow::RequestType));
//   layouts_[0] = layout_.MakeLayout();      // 멤버 배열 — 보기가 빌려 다시 지을 때마다 읽는다
//   args.instanceLayouts = layouts_;
//
// 수명: 세부 보기가 놓일 때까지 산다(보기가 이 객체를 부른다). UI 스레드 전용이다.
class FontDetailsLayout final {
public:
    FontDetailsLayout() noexcept = default;

    FontDetailsLayout(const FontDetailsLayout&) = delete;
    FontDetailsLayout& operator=(const FontDetailsLayout&) = delete;

    // document는 Detach까지 산다. requestType은 사용자가 다른 종류를 고르면 부른다. 비우면 고르기는
    // 아무 일도 하지 않는다.
    void Attach(const EditDocument& document, ObjectHandle font,
                Delegate<void(FontCacheType)>&& requestType = {}) noexcept;
    void Detach() noexcept;

    // 세부 보기에 걸 배치다(이 객체를 가리킨다).
    InspectorInstanceLayout MakeLayout() noexcept;
    // 문서가 바뀌었다. 종류나 알림이 달라졌으면 다시 짓게 한다.
    void OnDocumentChanged() const noexcept;

    // 마지막으로 지을 때 기본 크기가 범위 밖이었는지다(시험).
    bool WarnsAboutSize() const noexcept {
        return shown_.isSizeWrong;
    }

    // 마지막으로 지을 때 배율이 0보다 크지 않았는지다(시험). Prebaked만 본다.
    bool WarnsAboutScaling() const noexcept {
        return shown_.isScalingWrong;
    }

    // Font Type의 값 칸을 만든다(시험이 바로 부른다).
    Result<SharedPtr<ui::Element>> MakeTypeValue(Allocator& allocator) noexcept;

private:
    // 배치가 달라지는 값이다.
    struct Shown {
        FontCacheType type = FontCacheType::OnDemand;
        bool isSizeWrong = false;
        bool isScalingWrong = false;

        friend bool operator==(const Shown&, const Shown&) noexcept = default;
    };

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddTypeRow(InspectorLayoutBuilder& layout) noexcept;
    void RequestType(FontCacheType type) const noexcept;
    // 지금 값이다. 읽지 못하면 앞의 값이다.
    Shown Read() const noexcept;

    const EditDocument* document_ = nullptr;
    ObjectHandle font_{};
    Delegate<void(FontCacheType)> requestType_{};
    InspectorRefreshRequest refresh_{};
    InspectorRowUi rowUi_{};
    Shown shown_{};
};

} // namespace rocks::editor
