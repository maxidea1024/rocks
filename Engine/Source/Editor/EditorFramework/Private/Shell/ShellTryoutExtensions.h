#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Engine/Engine.h>

namespace rocks::editor {

class ShellExtensions;

// 세션 하나에 넣은 Tryout 확장이다(Docs/Design/AudioSystem 3.60c.3절). 세션을 시작할 때 등록된
// 것을 적어 두고, 시작과 끝을 그 확장에만 알린다. 등록이 사라진 확장은 부르지 않는다. 코드 lease
// 사본은 세션 Engine보다 오래 쥔다.
//
// 사용(TryoutPlayer):
//   if (!extensions.Collect(subsystems)) { /* 시작 실패 */ }
//   ... 세션 시작 뒤: extensions.NotifyStarted(engine);
//   ... Engine을 끝내기 직전: extensions.NotifyEnding(engine);
//   session.Reset();
//   extensions.Clear();
class ShellTryoutExtensions final {
public:
    // registry는 이 객체보다 오래 산다.
    ShellTryoutExtensions(Allocator& allocator, ShellExtensions& registry) noexcept
        : registry_(registry), entries_(allocator) {
    }

    ShellTryoutExtensions(const ShellTryoutExtensions&) = delete;
    ShellTryoutExtensions& operator=(const ShellTryoutExtensions&) = delete;

    // 지금 등록된 확장을 적고 그 EngineSubsystem을 subsystems 뒤에 더한다. 앞 세션의 것은 Clear로
    // 놓은 뒤에 부른다. 실패하면 적은 것을 비운다(subsystems에는 일부가 남을 수 있다). 오류: 셸이
    // 이미 넣은 Subsystem AlreadyExists(Error 로그), 할당 실패.
    Result<void> Collect(Array<EngineSubsystemType>& subsystems) noexcept;

    // 등록 순서로 started를 부른다. 세션마다 한 번만 부른다.
    void NotifyStarted(Engine& engine) noexcept;
    // 등록 역순으로 ending을 부른다. NotifyStarted가 오지 않았거나 이미 알렸으면 할 일이 없다.
    void NotifyEnding(Engine& engine) noexcept;

    // 적은 것과 lease를 놓는다. 세션 Engine을 부순 뒤에 부른다.
    void Clear() noexcept;

    // 이 세션에 넣은 확장인지다(등록을 놓은 뒤에도 Clear까지 참이다).
    bool Contains(uint64 extension) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        // 등록부의 확장 번호다.
        uint64 handle = 0;
        ModuleLease lease;
    };

    ShellExtensions& registry_;
    Array<Entry> entries_;
    bool started_ = false;
};

} // namespace rocks::editor
