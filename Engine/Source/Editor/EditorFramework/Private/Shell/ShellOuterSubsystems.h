#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks::editor {

// 편집 World의 바깥 subsystem 표다(Docs/Design/RocksStrata 40-PeerRequests.ko.md 40.10절 OS1 — UE
// 에디터 World의 subsystem은 GEditor·GEngine subsystem을 전역으로 찾지만, Rocks World는
// WorldDesc::outerSubsystems 창 하나로만 바깥을 찾는다). 셸이 하나를 두고 그 창(Lookup)을 편집
// 레벨 세션에 넣는다. Render 장면 연결(37장 STD194)과 Sparks 편집 session(ScriptRuntime EI6f3)이
// 같은 창을 쓴다.
//
// 넣는 쪽은 첫 레벨 열기 전에 넣는다(그 World의 subsystem Initialize가 본다 — 늦게 넣은 것은 다음
// 조회부터 보인다). 지울 때는 그 subsystem을 쓰는 레벨을 먼저 닫는다.
//
// 사용 예:
//   ShellOuterSubsystems outer(allocator);
//   if (auto added = outer.Add(SubsystemKeyOf<ScriptSession>(), &session); !added) { ... }
//   config.outerSubsystems = outer.Lookup();
//
// 수명: 표는 창을 받은 세션·World보다 오래 살고, 담은 subsystem은 표에서 지울 때까지 산다. UI
// 스레드 전용이다.
class ShellOuterSubsystems final {
public:
    explicit ShellOuterSubsystems(Allocator& allocator) noexcept;

    ShellOuterSubsystems(const ShellOuterSubsystems&) = delete;
    ShellOuterSubsystems& operator=(const ShellOuterSubsystems&) = delete;

    // key의 바깥 subsystem을 더한다. subsystem은 그 key의 typed 조회가 되돌리는 형의 포인터로
    // 넣는다(World OuterSubsystemLookup 계약 — 예: EngineSubsystem 키면 최파생 T*가 아니라
    // EngineSubsystem*를 void*로, 다중 상속 주소 어긋남을 막는다). 오류: 빈 key·null subsystem
    // InvalidArgument, 이미 있는 key AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Add(SubsystemKey key, void* subsystem) noexcept;

    // key를 지운다(없으면 아무것도 하지 않는다).
    void Remove(SubsystemKey key) noexcept;

    // key의 바깥 subsystem이다(없으면 nullptr).
    void* Find(SubsystemKey key) const noexcept;

    // 이 표를 읽는 조회 창이다(WorldDesc·EditorLevelSessionConfig의 outerSubsystems).
    OuterSubsystemLookup Lookup() const noexcept;

private:
    struct Entry {
        SubsystemKey key = nullptr;
        void* subsystem = nullptr;
    };

    Array<Entry> entries_;
};

} // namespace rocks::editor
