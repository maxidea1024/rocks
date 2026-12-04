#pragma once

#include "LogBuffer.h"

#include <Core/Diagnostics/LogLayout.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui::gallery {

// Output Log 견본 줄 모양이다(UE Output Log 기본처럼 시각 없이 "[수준][분류] 내용" — 스냅샷이
// 실행마다 같다).
inline constexpr StringView GalleryLogLayout = "[{Level}][{Category}] {Message}{Context}";

// 도구 로그를 Output Log 견본 버퍼로 보내는 sink다(어느 스레드에서나 Write — LogBuffer가 잠근다).
// buffer는 sink보다 오래 산다(SharedPtr로 쥔다).
//
// 사용 예:
//   GalleryLogSink sink(buffer);
//   (void)logSystem.AddSink(sink);
class GalleryLogSink final : public RuntimeLogSink {
public:
    explicit GalleryLogSink(SharedPtr<LogBuffer> buffer) noexcept;
    Result<void> Write(const LogEvent& event) noexcept override;

private:
    SharedPtr<LogBuffer> buffer_;
    LogLayout layout_;
};

} // namespace rocks::ui::gallery
