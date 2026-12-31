#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Controls/SearchResultInfo.h>

namespace rocks::ui {

class Element;
class RichText;

} // namespace rocks::ui

namespace rocks::editor {

// 화면에 보이는 글에서 찾아 모두 칠하고, 그 가운데 하나를 고른다. 접혀 있는 것은 찾지 않는다.
// 대소문자(ASCII)를 가리지 않는다.
//
// 사용 예:
//   finder.SetText("light");
//   finder.Update(*list, viewTop);   // 글이 바뀔 때마다 다시 부른다
//   finder.Step(true);
class AssistantFinder final {
public:
    explicit AssistantFinder(Allocator& allocator) noexcept;
    ~AssistantFinder() noexcept;
    AssistantFinder(const AssistantFinder&) = delete;
    AssistantFinder& operator=(const AssistantFinder&) = delete;

    // 다음 Update부터 찾는다. 비우면 칠한 것도 지운다.
    void SetText(StringView text) noexcept;

    StringView GetText() const noexcept {
        return text_.View();
    }

    // root 아래의 글에서 다시 찾는다. 고른 것이 남아 있으면 그대로 두고, 없으면 창 좌표 top이나 그
    // 아래의 첫 것을 고른다. 그것도 없으면 마지막 것이다.
    void Update(ui::Element& root, float top) noexcept;
    // 다음 것이나 앞의 것을 고른다. 끝에서는 반대쪽 끝으로 간다. 찾은 것이 없으면 거짓이다.
    bool Step(bool forward) noexcept;

    // 고른 것의 순서와 찾은 수다. 찾는 글이 없으면 비어 있다.
    Optional<ui::SearchResultInfo> Result() const noexcept;
    // 고른 것의 창 좌표 상자다. 없거나 아직 배치되지 않았으면 비어 있다.
    Optional<Box2<float>> CurrentBounds() const noexcept;

private:
    struct Match {
        SharedPtr<ui::RichText> text;
        usize begin = 0;
        usize end = 0;
    };

    void Collect(ui::Element& element) noexcept;
    void FindIn(const SharedPtr<ui::RichText>& text) noexcept;
    // 앞에서 칠한 것을 모두 지운다.
    void Unpaint() noexcept;
    void ForgetCurrent() noexcept;
    void ShowCurrent() noexcept;
    static Optional<Box2<float>> BoundsOf(const Match& match) noexcept;

    Allocator& allocator_;
    String text_;
    Array<Match> matches_;
    usize current_ = 0;
};

} // namespace rocks::editor
