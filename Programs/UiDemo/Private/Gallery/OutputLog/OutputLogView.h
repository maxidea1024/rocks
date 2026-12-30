#pragma once

#include "../GalleryParts.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class OutputLog;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// Output Log 견본이 쥐는 최근 로그 줄 수다(가장 오래된 줄부터 덮는다).
inline constexpr usize GalleryOutputLogCapacity = 1000;

// Output Log 탭이다(Docs/Design/UiToolkit 37.4절): 엔진 OutputLog 부품 하나와 그 명령 해석(help,
// clear — 이 보기만 비움, log <내용>, 그 밖은 ConfigContext가 있으면 엔진 콘솔 명령 — 명령 이름은
// 대소문자 무시). 명령 메아리·답은 sink에 바로
// 쓴다(분류 "Console" — 로그 시스템을 거치지 않아 바로 보인다). 제안은 명령 이름 셋, 이력은 실행한
// 명령이다.
//
// 사용 예:
//   auto view = SharedPtr<OutputLogView>::TryMake(allocator, allocator, sink, config);
//   if (!view) { return view.Error(); }
//   if (auto ready = view.Value()->Initialize(shaper); !ready) { return ready; }
class OutputLogView final : public Element {
    ROCKS_UI_ELEMENT(OutputLogView, Element)

public:
    // sink는 비면 안 된다(Initialize가 InvalidArgument). config는 없어도 된다(콘솔 명령 없음).
    OutputLogView(Allocator& allocator, SharedPtr<RingLogSink> sink,
                  config::ConfigContext* config) noexcept;
    // 부품을 만든다. sink가 없으면 InvalidArgument, 할당·글자 설정 실패는 그 오류다.
    Result<void> Initialize(const SharedPtr<TextShaper>& shaper) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    // 입력 한 줄을 실행한다(입력 상자 Enter와 같다).
    void Execute(StringView command) noexcept;
    // 보이는 줄 중 text를 담은 줄이 있는지다(self-test).
    bool HasLine(StringView text) const noexcept;
    OutputLog* LogPart() const noexcept;
    // 명령 메아리·답을 sink에 쓴다(실패는 남긴다 — 줄 하나를 잃는다).
    void WriteLine(StringView text) noexcept;

private:
    Allocator& allocator_;
    SharedPtr<RingLogSink> sink_;
    config::ConsoleInputPort console_;
    bool consoleAvailable_ = false;
    SharedPtr<OutputLog> log_;
    Array<String> history_;
};

} // namespace rocks::ui::gallery
