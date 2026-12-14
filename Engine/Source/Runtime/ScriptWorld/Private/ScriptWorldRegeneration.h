#pragma once

#include <Core/Containers/Array.h>
#include <ScriptRuntime/ScriptRegeneration.h>
#include <World/ActorRegeneration.h>

// World의 R3 재생성 처리기다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 c4b-D5): World
// Actor 재생성 도우미(32.38절 c3)로 옛 Actor를 기록·즉시 종료하고 같은 Entity로 새 Actor를 만들어
// 기록을 되쓴다. ScriptSession이 쥐고 runtime을 World에 묶는 동안 둔다. 공개 API가 아니다.
namespace rocks {

class World;

namespace detail {

class ScriptWorldRegeneration final : public ScriptRegenerationHandler {
public:
    explicit ScriptWorldRegeneration(Allocator& allocator) noexcept;

    // 기록할 World다(null이면 묶이지 않았다 — 모든 호출이 WrongContext).
    void SetWorld(World* world) noexcept;

    Result<void> Capture(Span<const ObjectHandle> objects) noexcept override;
    Result<void> End(Span<const ObjectHandle> objects) noexcept override;
    Result<ObjectHandle> Spawn(ObjectHandle old) noexcept override;
    Result<void> Restore(ObjectHandle old, ObjectHandle fresh,
                         Span<const ScriptRegenerationPair> pairs,
                         ScriptRegenerationRestoreReport& report) noexcept override;
    Result<void> Finish(ObjectHandle fresh) noexcept override;
    void Discard(ObjectHandle fresh) noexcept override;
    void Reset() noexcept override;

private:
    // 옛 Actor의 기록이다(없으면 null).
    ActorRegenerationRecord* Find(ObjectHandle old) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    Array<ActorRegenerationRecord> records_;
};

} // namespace detail

} // namespace rocks
