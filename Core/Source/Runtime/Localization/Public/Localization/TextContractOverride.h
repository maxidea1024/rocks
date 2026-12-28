#pragma once

#include <Base/Types.h>

namespace rocks {

// Text::Format의 계약 위반을 어떻게 처리하는지다(Docs/Design/Localization 4.6절 "LZ21b 구현
// 규칙"). 기본값은 Release가 Report, 그 밖의 구성이 Stop이다.
enum class TextContractMode : uint8 {
    // Error 로그를 남기고 프로세스를 멈춘다(Fatal).
    Stop,
    // Error 로그를 남기고 계속한다: 남는 인자는 빼고, 빈 Text 인자는 빈 글자로 넣고, 빈 pattern은
    // 빈 Text, 그 밖은 pattern 그대로의 Text를 돌려준다.
    Report
};

// 시험 전용이다: 이 범위 동안 호출 스레드의 처리를 바꾼다. 어느 구성의 시험 실행 파일에서든 두
// 처리를 모두 시험할 때 쓴다. 다른 스레드에는 영향이 없다(thread-local). 중첩할 수 있고(안쪽 범위가
// 끝나면 바깥 처리로 돌아간다), 다른 스레드로 넘기지 않는다.
//
// 사용 예:
//   {
//       ScopedTextContractOverride scope(TextContractMode::Report);
//       Text line = Text::Format(pattern, {{"Unused", 1}});   // 멈추지 않고 Error 로그를 남긴다
//   }
class ROCKS_LOCALIZATION_API ScopedTextContractOverride {
public:
    explicit ScopedTextContractOverride(TextContractMode mode) noexcept;
    ~ScopedTextContractOverride() noexcept;

    ScopedTextContractOverride(const ScopedTextContractOverride&) = delete;
    ScopedTextContractOverride& operator=(const ScopedTextContractOverride&) = delete;

private:
    TextContractMode previous_;
};

} // namespace rocks
