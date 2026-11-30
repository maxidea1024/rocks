#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>

namespace rocks::ui {

// 화면 색 읽기 한 번의 결과다. position은 OS 화면 좌표(픽셀)의 커서 자리, color는 그 화소의 선형
// 색이다(sRGB 바이트를 디코딩 — UE GetScreenPixelColor는 감마 인자를 무시한다).
struct ScreenColorSample {
    IntVec2 position{};
    LinearColor color{};
};

// 창 호스트가 주는 화면 색 서비스다(Docs/Design/UiToolkit 25.8절 — UE FPlatformApplicationMisc::
// GetScreenPixelColor). 스포이드가 켜진 동안 프레임마다 지금 OS 커서 아래 화소를 읽는다. UiCore는
// 플랫폼을 모르므로 창 호스트가 platform::ReadScreenColorUnderCursor로 구현해 Application에 단다.
// 화면 색을 읽을 수 없는 플랫폼(Android 등)은 서비스를 달지 않는다 — 스포이드 버튼이 비활성이 된다.
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(창 호스트):
//   class HostScreenColor final : public ScreenColorService {
//       Result<ScreenColorSample> ReadUnderCursor() noexcept override {
//           return platform::ReadScreenColorUnderCursor();
//       }
//   };
//   (void)app.SetScreenColorService(service);
class ScreenColorService {
public:
    virtual ~ScreenColorService() noexcept = default;
    // 지금 커서 자리와 그 아래 화소 색이다. 읽지 못하면(데스크톱 밖·보안 데스크톱) NotReady
    // 등이고 호출자는 그 프레임의 색을 바꾸지 않는다.
    virtual Result<ScreenColorSample> ReadUnderCursor() noexcept = 0;
};

} // namespace rocks::ui
