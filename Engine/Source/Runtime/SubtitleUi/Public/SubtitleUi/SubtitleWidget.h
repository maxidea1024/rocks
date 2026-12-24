#pragma once

#include <AudioAssets/SubtitleTypes.h>
#include <Localization/Text.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks {

// 자막 세 종류를 그리는 화면이다(UE USubtitleWidget — Docs/Design/AudioSystem 3.59.4절).
// SubtitleDisplaySubsystem이 만들어 게임 viewport에 붙이고 보일 글자가 바뀔 때마다 SetLine을
// 부른다.
//
// 이름으로 찾는 하위 Widget(모두 선택): 글자 `dialogueText`·`captionText`·`descriptionText`
// (TextLabelWidget), 배경 `dialogueBorder`·`captionBorder`·`descriptionBorder`(BorderWidget). 글자
// 칸이 없는 종류는 보이지 않는다. 트리 root가 비었으면 기본 트리(화면 아래 가운데, 위에서부터 화면
// 해설·자막 방송·대사)를 짓는다. 게임은 이 클래스를 컨트롤러로 쓰는 WidgetAsset을 만들어 설정
// SubtitleUiSettings::widget에 적거나, 파생해 연출을 더한다.
//
// 사용 예(파생 — 글자가 바뀔 때 연출):
//   void OnLineChanged(ObjectRegistry& objects, SubtitleType type, const Text& text) noexcept
//       override {
//       if (type == SubtitleType::Subtitle && !text.IsEmpty()) {
//           (void)PlayAnimation(objects, "FadeIn"_animation);
//       }
//   }
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_SUBTITLEUI_API SubtitleWidget : public ui::UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit SubtitleWidget(Allocator& allocator) noexcept;

    // 그 종류의 글자를 바꾼다. 빈 text면 글자와 배경을 접고, 아니면 글자를 넣고 입력을 받지 않는
    // 상태로 보인다. 아직 Initialize 전이면 먼저 초기화한다. 오류: 범위 밖 type은 InvalidArgument,
    // Initialize·글자 넣기 오류(글꼴 서비스가 없는 트리는 NotReady)는 그대로다.
    Result<void> SetLine(ObjectRegistry& objects, SubtitleType type, const Text& text) noexcept;

    // 그 종류의 글자가 지금 보이는지다.
    bool IsLineShown(SubtitleType type) const noexcept;

protected:
    // SetLine이 글자를 바꾼 뒤 부른다. text가 비었으면 접힌 것이다. 기본 구현은 아무것도 하지
    // 않는다.
    virtual void OnLineChanged(ObjectRegistry& objects, SubtitleType type,
                               const Text& text) noexcept;

    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    friend class SubtitleDisplaySubsystem;

    Result<void> BuildDefaultTree(ObjectRegistry& objects, ui::WidgetTree& widgets) noexcept;
    // 기본 트리의 긴 줄을 나누는 너비를 화면 너비(UI 좌표)에 맞춘다. 게임이 준 트리는 제 배치를
    // 따르므로 손대지 않는다.
    Result<void> FitToScreen(ObjectRegistry& objects, float screenWidth) noexcept;
    // 하위 Widget을 찾아 모두 접는다(에셋에 적힌 예시 글자가 보이지 않게).
    Result<void> BindParts(ObjectRegistry& objects, const ui::WidgetTree& widgets) noexcept;

    ROCKS_NATIVE() ObjectHandle texts_[SubtitleTypeCount];
    ROCKS_NATIVE() ObjectHandle borders_[SubtitleTypeCount];
    ROCKS_NATIVE() bool shown_[SubtitleTypeCount] = {};
    // 기본 트리를 코드로 지었는지다.
    ROCKS_NATIVE() bool builtIn_ = false;
    // 이 화면을 쥔 SubtitleDisplaySubsystem의 표식이다(비교에만 쓴다). viewport에 붙지 않은
    // 동안에도 두 World가 한 화면을 함께 쥐지 못하게 한다.
    ROCKS_NATIVE() const void* display_ = nullptr;
};

} // namespace rocks
