#include "SkyCarrierHud.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierTour.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Engine/Engine.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <World/World.h>

namespace sandbox {

namespace {

using namespace rocks;

inline constexpr LogCategory LogSkyCarrierHud{"Sandbox.SkyCarrierHud"};

// 글자 그림(T_CourseHud)이다: 크기와, 숫자 한 칸의 크기(픽셀)다.
constexpr float SheetWidth = 1024.0f;
constexpr float SheetHeight = 512.0f;
constexpr float CellWidth = 64.0f;
constexpr float CellHeight = 88.0f;
constexpr char HudDigits[] = "0123456789:./+-";
constexpr int32 DigitPieces = static_cast<int32>(sizeof(HudDigits)) - 1;

// 숫자 다음의 조각(낱말)이 그림에서 차지하는 자리(픽셀)다.
struct Piece {
    float x;
    float y;
    float width;
    float height;
};

enum HudWord : int32 {
    RingWord = DigitPieces,
    TimeWord,
    ScoreWord,
    SpeedWord,
    TitleWord,
    ClearWord,
    GoWord
};

constexpr Piece Words[] = {{0.0f, 96.0f, 112.0f, 56.0f},   {160.0f, 96.0f, 112.0f, 56.0f},
                           {320.0f, 96.0f, 144.0f, 56.0f}, {512.0f, 96.0f, 120.0f, 56.0f},
                           {672.0f, 96.0f, 264.0f, 56.0f}, {0.0f, 160.0f, 824.0f, 128.0f},
                           {0.0f, 296.0f, 212.0f, 128.0f}};

Piece PieceAt(int32 index) noexcept {
    if (index < DigitPieces) {
        return Piece{static_cast<float>(index) * CellWidth, 0.0f, CellWidth, CellHeight};
    }

    return Words[index - DigitPieces];
}

// 화면 배치다(세로 1080 기준 UI 단위).
constexpr float Margin = 64.0f;
constexpr float DigitHeight = 60.0f;
constexpr float DigitWidth = DigitHeight * CellWidth / CellHeight;
constexpr float DigitStep = DigitWidth * 0.74f;
constexpr float LabelHeight = 34.0f;
constexpr float LabelRatio = LabelHeight / 56.0f;
constexpr float PlateHeight = 118.0f;
constexpr float PlatePadding = 22.0f;
constexpr LinearColor Ink{0.62f, 0.95f, 1.0f, 1.0f};
constexpr LinearColor PlateColor{0.004f, 0.012f, 0.020f, 0.58f};
constexpr LinearColor PlateLine{0.10f, 0.55f, 0.75f, 0.55f};
constexpr float PlateRadius = 6.0f;

// 큰 글자와 덤 점수가 보이는 시간(초)이다.
constexpr double GoSeconds = 1.5;
constexpr double BonusSeconds = 0.9;
constexpr double ClearSeconds = 6.5;
constexpr double KilometersPerHour = 0.036;

// 화면 모서리 하나에 두는 판이다. anchor는 0이 왼쪽·위, 1이 오른쪽·아래다.
struct Corner {
    float x;
    float y;
};

// anchor에 맞춘 판의 왼쪽 위에서 (x, y)만큼 떨어진 자리다.
ui::CanvasSlot InPlate(const Corner& corner, float plateWidth, float x, float y, float width,
                       float height) noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(corner.x, corner.y);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = Vec2(0.0f, 0.0f);
    const float left = corner.x > 0.5f ? -Margin - plateWidth : Margin;
    const float top = corner.y > 0.5f ? -Margin - PlateHeight : Margin;
    slot.offset = Vec4(left + x, top + y, width, height);
    return slot;
}

ui::CanvasSlot Centered(float y, float width, float height) noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(0.5f, y);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = Vec2(0.5f, 0.5f);
    slot.offset = Vec4(0.0f, 0.0f, width, height);
    return slot;
}

float FadeOut(double since, double length) noexcept {
    return since < 0.0 || since > length
               ? 0.0f
               : static_cast<float>(1.0 - math::SmoothStep(0.6 * length, length, since));
}

} // namespace

SkyCarrierHud::SkyCarrierHud(Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PreRender;
}

void SkyCarrierHud::OnTick(const TickContext&) noexcept {
    double seconds = -1.0;
    (void)GetWorld().With<SkyCarrierTourCamera>(
        tour_, [&seconds](SkyCarrierTourCamera& tour) noexcept {
            seconds = tour.IsActive() ? tour.TourSeconds() : -1.0;
        });
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool racing = seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                        leg == SkyCarrierSortieLeg::Course;
    // 글자 그림은 붙일 때부터 읽으므로 코스가 시작되기 전에 미리 만들어 숨겨 둔다.
    if (!canvas_ && !failed_) {
        if (auto built = Build(); !built) {
            failed_ = true;
            Detach();
            Log::Error(LogSkyCarrierHud, "The sky course display could not be made ({Error})",
                       ErrorCodeName(built.Error()));
        }
    }

    if (!canvas_) {
        return;
    }

    canvas_->SetVisibility(racing ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (racing) {
        Update(legSeconds);
    }
}

void SkyCarrierHud::OnDestroy(EndPlayReason) noexcept {
    Detach();
}

void SkyCarrierHud::Detach() noexcept {
    const auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(GetWorld());
    GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (canvas_ && viewport != nullptr && viewport->FullScreenLayer()) {
        (void)viewport->FullScreenLayer()->RemoveChild(*canvas_);
    }

    Digits* const lines[] = {&rings_, &time_, &score_, &speed_, &bonus_};
    for (Digits* digits : lines) {
        *digits = Digits{};
    }

    banner_ = Picture{};
    canvas_.Reset();
}

Result<void> SkyCarrierHud::Build() noexcept {
    const auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(GetWorld());
    GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (letters_.IsNull() || viewport == nullptr || !viewport->FullScreenLayer()) {
        // 화면이 없는 실행이다. 다시 묻지 않는다.
        failed_ = true;
        return Result<void>::Success();
    }

    auto canvas = SharedPtr<ui::AnchorCanvas>::TryMake(allocator_, allocator_);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    canvas_ = Move(canvas.Value());
    struct Panel {
        Corner corner;
        float width;
        int32 label;
        usize digits;
        Digits* target;
        // 낱말이 숫자 뒤에 오는가다(속력의 단위).
        bool labelAfter;
    };

    const Panel panels[] = {{{0.0f, 0.0f}, 250.0f, RingWord, 5, &rings_, false},
                            {{1.0f, 0.0f}, 330.0f, TimeWord, 8, &time_, false},
                            {{1.0f, 1.0f}, 250.0f, ScoreWord, 5, &score_, false},
                            {{0.0f, 1.0f}, 250.0f, SpeedWord, 4, &speed_, true}};
    for (const Panel& panel : panels) {
        const Piece word = PieceAt(panel.label);
        const float labelWidth = word.width * LabelRatio;
        const float labelX =
            panel.labelAfter ? panel.width - PlatePadding - labelWidth : PlatePadding - 4.0f;
        const float labelY = panel.labelAfter ? PlateHeight - LabelHeight - 14.0f : 8.0f;
        const float digitsY = panel.labelAfter ? 30.0f : 46.0f;
        auto made =
            AddPlate(InPlate(panel.corner, panel.width, 0.0f, 0.0f, panel.width, PlateHeight));
        Picture label;
        if (made) {
            made = AddPicture(
                InPlate(panel.corner, panel.width, labelX, labelY, labelWidth, LabelHeight), label);
        }

        if (made) {
            Set(label, panel.label, 0.8f);
            made = AddDigits(InPlate(panel.corner, panel.width, PlatePadding - 8.0f, digitsY,
                                     DigitWidth, DigitHeight),
                             panel.digits, *panel.target);
        }

        if (!made) {
            return made;
        }
    }

    Picture title;
    const Piece titlePiece = PieceAt(TitleWord);
    auto made =
        AddPicture(Centered(0.075f, titlePiece.width * 0.8f, titlePiece.height * 0.8f), title);
    if (made) {
        Set(title, TitleWord, 0.85f);
        const Piece banner = PieceAt(ClearWord);
        made = AddPicture(Centered(0.30f, banner.width, banner.height), banner_);
    }

    if (made) {
        ui::CanvasSlot first = Centered(0.50f, DigitWidth, DigitHeight);
        first.offset.x = -DigitStep * 1.5f;
        made = AddDigits(first, 4, bonus_);
    }

    if (!made) {
        return made;
    }

    ui::CanvasSlot whole;
    whole.anchorMax = Vec2(1.0f, 1.0f);
    whole.offset = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    whole.alignment = Vec2(0.0f, 0.0f);
    return viewport->FullScreenLayer()->TryAddSlot(canvas_, whole);
}

Result<void> SkyCarrierHud::AddPlate(const ui::CanvasSlot& slot) noexcept {
    auto plate = SharedPtr<ui::Image>::TryMake(allocator_, allocator_);
    if (!plate) {
        return Result<void>::Failure(plate.Error());
    }

    auto painted =
        plate.Value()->SetBrush(ui::Brush::RoundedBox(PlateColor, PlateRadius, PlateLine, 1.5f));
    if (!painted) {
        return painted;
    }

    return canvas_->TryAddSlot(plate.Value(), slot);
}

Result<void> SkyCarrierHud::AddPicture(const ui::CanvasSlot& slot, Picture& picture) noexcept {
    auto image = SharedPtr<ui::Image>::TryMake(allocator_, allocator_);
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    picture.image = Move(image.Value());
    picture.image->SetAssetBrush(ui::UiAssetKey{letters_.value});
    return canvas_->TryAddSlot(picture.image, slot);
}

Result<void> SkyCarrierHud::AddDigits(const ui::CanvasSlot& first, usize count,
                                      Digits& digits) noexcept {
    ui::CanvasSlot slot = first;
    digits.count = count;
    for (usize index = 0; index < count; ++index) {
        if (auto added = AddPicture(slot, digits.cells[index]); !added) {
            return added;
        }

        slot.offset.x += DigitStep;
    }

    return Result<void>::Success();
}

void SkyCarrierHud::Set(Picture& picture, int32 piece, float opacity) noexcept {
    if (picture.piece == piece && picture.opacity == opacity) {
        return;
    }

    picture.piece = piece;
    picture.opacity = opacity;
    const Piece at = PieceAt(piece);
    ui::Brush brush;
    brush.imageSize = Vec2(at.width, at.height);
    brush.uv = Box2<float>{{at.x / SheetWidth, at.y / SheetHeight},
                           {(at.x + at.width) / SheetWidth, (at.y + at.height) / SheetHeight}};
    brush.tint = Ink;
    brush.tint.a = opacity;
    // 상수 조각이라 실패하지 않는다.
    (void)picture.image->SetBrush(brush);
}

void SkyCarrierHud::Write(Digits& digits, StringView text, float opacity) noexcept {
    for (usize index = 0; index < math::Min(digits.count, text.ByteCount()); ++index) {
        int32 piece = 0;
        while (piece < DigitPieces && HudDigits[piece] != text.Data()[index]) {
            ++piece;
        }

        // 표에 없는 글자(빈칸)는 숨긴다.
        const bool known = piece < DigitPieces;
        Set(digits.cells[index], known ? piece : 0, known ? opacity : 0.0f);
    }
}

void SkyCarrierHud::Update(double seconds) noexcept {
    const uint32 passed = SkyCarrierRingsPassed(seconds);
    const double finish = SkyCarrierRingAt(Vec3d(), SkyCarrierCourseRings - 1).seconds;
    char storage[MaxDigits + 8];
    FixedStringBuilder text{Span<char>(storage)};
    // 상수 서식과 자리수가 정해진 값이라 실패하지 않는다.
    const auto write = [this, &text](Digits& digits, StringView format,
                                     const auto&... values) noexcept {
        text.RewindTo(0, false);
        (void)text.TryAppendFormat(format, values...);
        Write(digits, text.View());
    };
    write(rings_, "{:02}/{:02}", passed, SkyCarrierCourseRings);
    const auto hundredths = static_cast<uint32>(math::Min(seconds, finish) * 100.0);
    write(time_, "{:02}:{:02}.{:02}", hundredths / 6000 % 100, hundredths / 100 % 60,
          hundredths % 100);
    write(score_, "{:05}", passed * SkyCarrierRingScore % 100000);
    write(speed_, "{:4}",
          static_cast<uint32>(SkyCarrierCourseSpeedAt(seconds) * KilometersPerHour) % 10000);

    Write(bonus_, "+500", FadeOut(SkyCarrierSinceRing(seconds), BonusSeconds));
    if (seconds >= finish) {
        Set(banner_, ClearWord, FadeOut(seconds - finish, ClearSeconds));
    } else {
        // 짧은 글자는 그림의 비율이 달라 자리도 바꾼다.
        Set(banner_, GoWord, FadeOut(seconds, GoSeconds));
    }

    const Piece shown = PieceAt(banner_.piece);
    (void)canvas_->SetSlot(*banner_.image, Centered(0.30f, shown.width, shown.height));
}

} // namespace sandbox
