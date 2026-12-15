#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

// clip 누수 셈에서 회전 경계(볼록 사각형) 둘레로 봐주는 화소 수다(회전 경계의 부분 덮임·래스터
// 규칙 차이 — Docs/Design/UiToolkit 49.4절 UO3b). 축 정렬 사각형은 정수 경계라 scissor·채우기에
// 부분 덮임이 없어 띠를 두지 않는다(1화소 scissor 오차도 누수로 잡는다).
inline constexpr uint32 ClipMaskAntialiasBand = 1;

// 누수 셈 결과다.
struct PixelLeaks {
    // 마스크 밖(회전 경계 띠 밖) 화소 중 바탕과 다른 화소 수다.
    uint64 count = 0;
    // 처음(행 우선) 누수 화소다(count가 0이면 뜻이 없다).
    uint32 firstX = 0;
    uint32 firstY = 0;
};

// 픽셀 비교 장면의 허용 영역 마스크다(UO3b). 장면이 그려도 되는 영역(clip 칸 경계, 회전 clip의
// 볼록 사각형, 지연 그리기·팝업 영역)을 화소 중심 기준으로 채운다. 그 밖이면서 회전
// 경계(AddConvexQuad) 화소에서 띠(band 화소 — 체비쇼프 거리) 밖인 화소가 바탕과 다르면 누수다.
//
// 사용 예:
//   PixelMask mask(allocator);
//   (void)mask.Reset(128, 96);
//   mask.AddRect(16, 16, 48, 32);
//   auto leaks = mask.CountLeaks(rgba, background, ClipMaskAntialiasBand, tolerance, &marks);
class PixelMask {
public:
    explicit PixelMask(Allocator& allocator) noexcept;

    // width × height 빈 마스크로 만든다. 크기가 0이면 InvalidArgument, 할당 실패는 OutOfMemory다.
    Result<void> Reset(uint32 width, uint32 height) noexcept;
    uint32 Width() const noexcept;
    uint32 Height() const noexcept;
    // 화소 중심이 [x, x + width) × [y, y + height) 안인 화소를 채운다(마스크 밖은 무시). 띠가 없다.
    void AddRect(float x, float y, float width, float height) noexcept;
    // 화소 중심이 볼록 사각형 안(변 위 포함)인 화소를 채운다. 꼭짓점은 둘레 순서(어느 방향이든)다.
    // 이 화소 둘레 band 화소는 누수로 세지 않는다.
    void AddConvexQuad(const Vec2 (&corners)[4]) noexcept;
    // rgba(마스크 크기 RGBA8)에서 누수를 센다. background는 RGBA 한 화소(4 byte)이고, 채널 차이가
    // tolerance를 넘으면 다르다. marks가 있으면 화소마다 1 byte(누수면 1, 아니면 0)를 채운다(누수
    // 그림 — MakePixelMarkImage). 크기가 맞지 않으면 InvalidArgument, marks 할당 실패는
    // OutOfMemory다.
    Result<PixelLeaks> CountLeaks(Span<const uint8> rgba, Span<const uint8> background, uint32 band,
                                  uint8 tolerance, Array<uint8>* marks = nullptr) const noexcept;

private:
    // (x, y)에서 체비쇼프 거리 band 안에 회전 경계 화소가 있으면 true다.
    bool IsNearBanded(uint32 x, uint32 y, uint32 band) const noexcept;

    // 화소마다 0(빈 화소)·PixelMaskExact(사각형)·PixelMaskBanded(회전 경계)다.
    Array<uint8> filled_;
    uint32 width_ = 0;
    uint32 height_ = 0;
};

} // namespace rocks::ui
