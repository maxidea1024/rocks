#pragma once

#include <Core/Optional.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;
class ConsoleSink;

} // namespace rocks::config

namespace rocks::editor {

// navmesh 표시를 켜고 끄는 CVar다(Docs/Design/Navigation 9장 ND73).
inline constexpr StringView LevelNavigationDrawVariable = "navigation.draw";

// Show 메뉴의 Navigation이다(Docs/Design/RocksStrata 37.19절 STD378 — UE show flag Navigation).
// 셸 설정 문맥의 navigation.draw를 읽고 바꾼다. 문맥이 하나라 모든 레벨 viewport가 같은 값을 본다.
// 바꾼 값은 다음 설정 Sync에 들고 저장하지 않는다.
//
// 사용 예:
//   LevelNavigationDisplay display(allocator);
//   display.Attach(args.settings);
//   if (display.IsAvailable()) { display.Toggle(); }
//
// 수명: 문맥이 이 객체보다 오래 산다. 셸 UI 스레드 전용이다.
class LevelNavigationDisplay {
public:
    explicit LevelNavigationDisplay(Allocator& allocator) noexcept;
    ~LevelNavigationDisplay() noexcept;

    LevelNavigationDisplay(const LevelNavigationDisplay&) = delete;
    LevelNavigationDisplay& operator=(const LevelNavigationDisplay&) = delete;

    // 읽고 바꿀 문맥이다(null이면 없는 것으로 본다).
    void Attach(config::ConfigContext* settings) noexcept;

    // 변수가 등록돼 있는가다(Navigation 모듈이 없는 빌드에는 없다).
    bool IsAvailable() const noexcept;
    // 지금 켜져 있는가다(마지막 Sync의 값).
    bool IsShown() const noexcept;
    // 반대 값을 넣는다. 다음 Sync에 적용된다. Sync 전에 다시 부르면 넣은 값의 반대다. 거부되면
    // Warning이고 값은 그대로다.
    void Toggle() noexcept;
    // 켜거나 끈다(Show ▸ Use Defaults는 끈다). 이미 그 값이면(넣은 값 포함) 할 일이 없다. 나머지는
    // Toggle과 같다.
    void SetShown(bool shown) noexcept;
    // 지난 Attach나 HasChanged 뒤에 값이 바뀌었는가다(설정 Sync 알림에서 부른다).
    bool HasChanged() noexcept;

private:
    Allocator& allocator_;
    config::ConfigContext* settings_ = nullptr;
    SharedPtr<config::ConsoleSink> sink_;
    bool shown_ = false;
    // 넣었고 아직 Sync하지 않은 값이다.
    Optional<bool> queued_;
};

} // namespace rocks::editor
