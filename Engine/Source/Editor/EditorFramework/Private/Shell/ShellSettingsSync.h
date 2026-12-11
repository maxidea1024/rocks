#pragma once

#include <Core/Error.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 셸 프레임의 설정 sync 지점이다(Docs/Design/RocksStrata 31장 세부 11). 프레임 맨 앞에서 호스트
// 설정 문맥을 Sync해 hot reload가 표시한 파일·다른 스레드 쓰기를 적용하고 OnSynced(설정 화면의 바깥
// 변경 처리)를 부른다. Sync 호출 오류는 처음 한 번과 오류 코드가 바뀔 때만 Error로 남기고, 다시
// 성공하면 Info를 한 번 남긴다(프레임마다 같은 줄을 찍지 않는다). 소유 스레드(셸 스레드) 전용이다.
//
// 사용 예:
//   ShellSettingsSync settingsSync(args.settings);   // null이면 할 일이 없다
//   ... 프레임마다 settingsSync.Tick();
class ShellSettingsSync {
public:
    // settings는 없을 수 있다(시험 호스트). 있으면 이 객체보다 오래 산다.
    explicit ShellSettingsSync(config::ConfigContext* settings) noexcept : settings_(settings) {
    }

    // Sync 한 번이다. 반환: 이번 Sync가 성공했는지(문맥이 없으면 참).
    bool Tick() noexcept;

    // 마지막으로 기록한 Sync 오류다(None이면 성공 중).
    ErrorCode LastError() const noexcept {
        return reported_;
    }

private:
    config::ConfigContext* settings_;
    ErrorCode reported_ = ErrorCode::None;
};

} // namespace rocks::editor
