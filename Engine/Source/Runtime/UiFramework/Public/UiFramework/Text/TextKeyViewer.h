#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <UiFramework/Application/InputPreview.h>

namespace rocks::ui {

class Application;
class TextLabel;
class TextShaper;

// 키 보기 툴팁의 줄을 out에 짓는다(Docs/Design/Localization 7.8절 "키 보기 구현 규칙" — 개발
// 빌드의 Ctrl+Alt+K). text를 이룬 번역 대상 부분(CollectTextKeyParts, 최대 TextKeyViewMaxParts)마다
// 한 줄이고 상태는 context에서 본다(DescribeTextKeyPart).
//
// - 코드 문구: `<키>  (<영역> · <상태>)` — 영역은 TextKeyArea.
// - 키 없는 Localized(에셋 문구): `id <TextId>  (<상태>)` — TextId는 Core Guid "{}" 표기(36자
//   소문자 표준형).
// - 부분이 없으면 `Not localized (value or invariant text)`, 넘쳤으면 끝 줄 `…and more`다.
// - 줄 사이는 `\n`이고 끝에는 붙이지 않는다. 글은 번역하지 않는 진단 표시다(영어).
//
// out의 이전 내용은 지운다. 오류: CollectTextKeyParts·DescribeTextKeyPart의 오류(무효 context
// InvalidArgument, 한도, 할당 실패)와 할당 실패. 실패하면 out은 빈다.
//
// 사용 예:
//   String lines(allocator);
//   if (DescribeTextKeyLines(label.BoundText(), host->TextContext(), lines)) {
//       auto content = MakePlainLabel(allocator, shaper, Text::FromValue(lines.View()), size);
//       // content를 ToolTip::Construct로 감싸 app.ShowToolTipAt(user, tip, pointer)로 연다.
//   }
ROCKS_UIFRAMEWORK_API Result<void>
DescribeTextKeyLines(const Text& text, const TextContextSnapshot& context, String& out) noexcept;

// 포인터 아래 레이블의 문구 키와 번역 상태를 툴팁으로 보이는 입력 전처리기다(Docs/Design/
// Localization 7.8절 — 개발 빌드 호스트가 건다, UE에 없는 Rocks 추가). 사용자마다 마지막 마우스
// 위치를 기억하고(소비하지 않는다), 그 사용자의 Ctrl·Alt가 눌린 채(Shift·Super 없이) K를 누르면
// (반복 아님) 창 내용(Application::GetContentRoot — 팝업 층 제외)에서 그 자리를 덮는 가장 안쪽
// 묶인 레이블(TextLabel::BoundText — 그리는 자식만, clip 밖 제외, 겹치면 위에 그린 것, 비활성
// 요소 포함, 덮는 것이 없으면 내용 루트가 아닌 맞은 요소 안의 유일한 묶인 레이블 — 버튼 여백)을
// 찾아 DescribeTextKeyLines의 줄을 Application::ShowToolTipAt으로 연다. 상태는 레이블이 붙은
// 호스트의 문맥(그 레이블을 보인 창 언어)으로 본다. 단축키는 레이블이 없어도 소비한다(Info 로그 `No
// bound text under the pointer`). 줄이나 툴팁을 만들지 못하면 Error 로그를 남기고 소비한다. 다른
// 키는 지나간다.
//
// SetOnTextPicked로 받을 쪽을 걸면 Shift를 더한 Ctrl+Alt+Shift+K도 받는다: 같은 규칙으로 찾은
// 문구를 받을 쪽에 넘긴다(Strata는 번역 패널에서 그 항목을 연다 — 7.10절 "LZ18c 구현 규칙").
//
// 수명: Attach가 돌려준 viewer를 버리면 전처리기를 뗀다. app·allocator는 viewer보다 오래 살아야
// 하고 shaper는 공유로 붙잡는다. 같은 app에 둘을 걸면 앞 것이 단축키를 소비한다.
//
// 사용 예(개발 빌드 호스트):
//   if constexpr (!IsReleaseBuild) {
//       auto viewer = TextKeyViewer::Attach(app, allocator, shaper);
//       if (!viewer) { return viewer.Error(); }
//       keyViewer = Move(viewer.Value());
//   }
class ROCKS_UIFRAMEWORK_API TextKeyViewer {
    // Attach만 만들 수 있게 하는 표지다.
    struct AttachKey {
        explicit AttachKey() = default;
    };

public:
    // 고른 문구, 그 문구를 보인 문맥, 레이블의 자리(창 좌표)다(부르는 동안만 유효하다).
    using TextPickHandler =
        Delegate<void(const Text&, const TextContextSnapshot&, const Box2<float>&)>;

    // app의 Engine 구간에 전처리기를 붙인다. 오류: 빈 shaper InvalidArgument, 할당 실패.
    //   auto viewer = TextKeyViewer::Attach(app, allocator, shaper);  // 버리면 뗀다
    static Result<UniquePtr<TextKeyViewer>> Attach(Application& app, Allocator& allocator,
                                                   const SharedPtr<TextShaper>& shaper) noexcept;

    TextKeyViewer(AttachKey, Application& app, Allocator& allocator,
                  const SharedPtr<TextShaper>& shaper) noexcept;
    ~TextKeyViewer() noexcept;
    TextKeyViewer(const TextKeyViewer&) = delete;
    TextKeyViewer& operator=(const TextKeyViewer&) = delete;

    // Ctrl+Alt+Shift+K로 고른 문구를 받을 쪽이다. 빈 delegate면 떼고, 그 단축키는 지나간다. 번역
    // 대상 부분이 있는 문구만 넘긴다. 값 문구는 넘기지 않고 키 보기 툴팁을 연다. handler는 입력
    // 처리 안에서 불리므로 이 viewer와 app을 없애거나 handler를 바꾸지 않는다(화면을 더하거나
    // 바꾸는 것은 된다).
    //   viewer->SetOnTextPicked(TextKeyViewer::TextPickHandler::CreateRaw(this, &Shell::PickText));
    void SetOnTextPicked(TextPickHandler&& handler) noexcept;

private:
    // 사용자 하나의 마지막 포인터 위치다.
    struct PointerPlace {
        uint32 user = 0;
        Vec2 position{};
    };

    bool Preview(const InputPreview& input) noexcept;
    void Remember(uint32 user, Vec2 position) noexcept;
    // 그 사용자의 포인터 아래 묶인 레이블이다. 없으면 Info 로그를 남기고 null이다.
    TextLabel* FindLabel(uint32 user, Vec2& position) const noexcept;
    void Show(uint32 user) noexcept;
    void Pick(uint32 user) noexcept;

    Application& app_;
    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Array<PointerPlace> pointers_;
    TextPickHandler onTextPicked_;
    uint64 preprocessor_ = 0;
};

} // namespace rocks::ui
