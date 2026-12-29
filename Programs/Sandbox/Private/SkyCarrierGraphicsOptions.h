#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace sandbox {

// 옵션창의 탭이다.
enum class SkyCarrierGraphicsTab : rocks::uint8 {
    Display,
    FrameRate,
    Scaling,
    Lighting,
    RayTracing,
    Sky,
    Effects,
    Detail,
    Osd,
    // 장면 대신 렌더러의 중간 결과를 보인다. 저장하지 않는다.
    Debug
};
inline constexpr rocks::usize SkyCarrierGraphicsTabCount = 10;

// 옵션의 값 하나다. assignments는 이 값이 바꿀 설정을 빈칸으로 이은 `이름=값` 목록이다. 이름은
// 여섯 가지다: `render.*`는 엔진 설정, `quality.*`는 엔진의 품질 묶음, `post.*`는 옵션 전용 후처리
// 볼륨의 값, `window.*`는 창의 값, `osd.*`는 화면 표시의 값, `debug.*`는 검증용 화면의 값이다.
// companions는 이 값을 고를 때 함께 고를 다른 줄의 값이다(같은 표기 — 업스케일러를 고르면 품질
// 모드도 정한다). offeredWhen은 이 값을 고를 수 있는 조건이다(shownWhen과 같은 표기): 맞지 않으면
// 창이 건너뛴다(간접광이 Radia가 아니면 Radia 반사는 돌지 않는다). formerLabel은 전에 쓰던
// 이름이다: 저장한 파일이 이름을 담으므로 이름을 고친 뒤에도 옛 파일을 읽는다.
struct SkyCarrierGraphicsChoice {
    const char* label;
    const char* assignments;
    const char* companions = "";
    const char* offeredWhen = "";
    const char* formerLabel = "";
};

// 옵션 한 줄이다. hint는 창 아래에 보이는 설명이다. shownWhen은 이 줄이 뜻을 갖는 조건이다:
// 빈칸으로 이은 `이름=값`과 `이름!=값`이 모두 맞을 때만 보인다(DLSS를 고르지 않았는데 업스케일러의
// 품질이 보이지 않는다). 비었으면 늘 보인다. alsoIn은 이 줄을 한 번 더 보일 탭이다(간접광은
// Lighting과 Ray Tracing에 있다). 같은 줄이라 값은 하나다.
struct SkyCarrierGraphicsOption {
    SkyCarrierGraphicsTab tab;
    const char* label;
    const char* hint;
    rocks::Span<const SkyCarrierGraphicsChoice> choices;
    const char* shownWhen = "";
    SkyCarrierGraphicsTab alsoIn = tab;
};

// 옵션의 수다.
inline constexpr rocks::usize SkyCarrierGraphicsOptionCount = 70;

// 옵션 전부다(Docs/Design/SkyCarrierDemo.ko.md "그래픽스 옵션"). 탭의 순서대로 이어져 있다. 엔진
// 설정이 늘면 표에 줄을 더한다.
//
// 사용 예:
//   for (const SkyCarrierGraphicsOption& option : SkyCarrierGraphicsOptions()) { ... }
rocks::Span<const SkyCarrierGraphicsOption> SkyCarrierGraphicsOptions() noexcept;

// 탭의 이름이다.
const char* SkyCarrierGraphicsTabName(SkyCarrierGraphicsTab tab) noexcept;

// assignments에서 다음 대입 하나를 name과 value로 떼어 낸다. 남은 것이 없으면 거짓이다.
//
// 사용 예:
//   StringView rest(choice.assignments), name, value;
//   while (NextSkyCarrierAssignment(rest, name, value)) { ... }
bool NextSkyCarrierAssignment(rocks::StringView& assignments, rocks::StringView& name,
                              rocks::StringView& value) noexcept;

} // namespace sandbox
