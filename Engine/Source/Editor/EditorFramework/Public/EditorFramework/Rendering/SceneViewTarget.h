#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <UiCore/Geometry.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

class ShellSceneRendering;

// 배치 변환의 축 길이다(창 DPI와 배치 배율 — 물리 픽셀 ÷ 논리 단위). UI 배치 변환은 균등 배율이라
// x축 하나로 잰다.
ROCKS_EDITORFRAMEWORK_API float SceneViewLayoutScale(const ui::Geometry& geometry) noexcept;

// 배치 크기(논리)와 배율로 물리 픽셀 크기를 셈한다(Docs/Design/RocksStrata 37장 STD198 — 축마다
// 반올림, 0.5 올림). 배율·크기가 유한한 양수가 아니면 그 축은 0이다.
//   SceneViewPixelSize(Vec2(101, 51), 1.5f);  // (152, 77)
ROCKS_EDITORFRAMEWORK_API IntVec2 SceneViewPixelSize(Vec2 layoutSize, float scale) noexcept;

// 장면을 그려 요소에 보이는 렌더 타깃 하나다(Docs/Design/RocksStrata 37장 STD198·STD200). 편집
// viewport와 Tryout 게임 화면이 함께 쓴다. 배치 크기에 맞춰 만들고 늘리고, 소멸이 놓는다.
//
// 사용 예:
//   if (target_.Fit(pixelSize_)) { MarkChanged(); }           // 배치에서
//   const auto handle = target_.Handle(pixelSize_);           // view를 채울 때마다
//   image.resource = target_.Texture();                       // 그리기(Fits가 참일 때)
//   target_.NoteDrawn();                                      // 장면 프레임이 받아들여진 뒤
//
// 수명: scenes는 이 객체보다 오래 산다. 셸 UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API SceneViewTarget final {
public:
    // scenes가 null이면 타깃을 만들지 않는다(장면 렌더 없는 호스트·시험).
    explicit SceneViewTarget(ShellSceneRendering* scenes) noexcept : scenes_(scenes) {
    }

    ~SceneViewTarget() noexcept;

    SceneViewTarget(const SceneViewTarget&) = delete;
    SceneViewTarget& operator=(const SceneViewTarget&) = delete;

    // 크기(물리 픽셀)를 맞춘다. 새로 만들었거나 크기를 바꿨으면 참이다(다시 그려야 한다). 크기가
    // 0이면(접힌 패널) 앞 타깃을 그대로 둔다. 실패하면 거짓이고 원인 Error를 남긴다(같은 오류가
    // 이어지면 한 번).
    bool Fit(IntVec2 size) noexcept;

    // size 크기의 타깃이 있는지다(실패해 옛 크기로 남은 타깃은 늘여 그리지 않는다).
    bool Fits(IntVec2 size) const noexcept {
        return !texture_.IsNull() && size.x > 0 && size.y > 0 && size_ == size;
    }

    // 지금 렌더 handle이다(크기를 바꾸면 달라지므로 view를 채울 때마다 읽는다). Fits가 거짓이면 빈
    // handle이다.
    render::RenderHandle Handle(IntVec2 size) const noexcept;

    // 타깃 내용이 바뀌었음을 UI 렌더러에 알린다(그리기 목록이 같아도 창을 다시 제출한다).
    void NoteDrawn() noexcept;

    // UI 텍스처다(없으면 빈 id).
    ui::UiTextureId Texture() const noexcept {
        return texture_;
    }

private:
    void ReportFailure(ErrorCode error, bool resize) noexcept;

    ShellSceneRendering* scenes_ = nullptr;
    ui::UiTextureId texture_{};
    IntVec2 size_{};
    // 마지막으로 남긴 만들기·크기 바꾸기 오류다(성공하면 지운다).
    ErrorCode reportedFailure_ = ErrorCode::None;
};

} // namespace rocks::editor
