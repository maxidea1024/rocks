#pragma once

#include <Inspector/InspectorPreferences.h>

namespace rocks::editor {

// 패널 내용 하나가 쥔 InspectorPreferences 붙이기다(Docs/Design/RocksStrata 31장 세부 12 — 패널
// 수명). Attach가 성공하면 부서질 때 Release한다. 붙이지 못하면(설정 문맥 없음·등록 없음 — 등록
// 없음은 InspectorPreferences가 Warning을 남겼다) 자기 값으로 계속한다.
class InspectorPreferencesUse {
public:
    InspectorPreferencesUse() noexcept = default;

    ~InspectorPreferencesUse() noexcept {
        Reset();
    }

    InspectorPreferencesUse(const InspectorPreferencesUse&) = delete;
    InspectorPreferencesUse& operator=(const InspectorPreferencesUse&) = delete;

    // settings가 있으면 preferences에 붙인다(사용자 파일은 실제 파일 시스템). 이미 붙였으면 먼저
    // 놓는다.
    void Attach(InspectorPreferences& preferences, config::ConfigContext* settings) noexcept;

    void Reset() noexcept {
        if (preferences_ != nullptr) {
            preferences_->Release();
            preferences_ = nullptr;
        }
    }

private:
    InspectorPreferences* preferences_ = nullptr;
};

} // namespace rocks::editor
