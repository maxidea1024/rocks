#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Ignis/UnbuiltLighting.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class IgnisValidityProvider;
class LevelLightingRegistry;
class World;

// 편집 World에서 다시 구워야 하는 물체를 프레임에 나눠 세는 계수기다(Docs/Design/Ignis 14.16.7절
// "다시 구워야 함" 표시 — UE NumUncachedStaticLightingInteractions 자리). 한 번 도는 동안에는 앞선
// 수를 그대로 주고 다 돌면 바꾼다.
//
// 다시 세는 때: Request를 불렀거나, provider의 Revision·World의 LightRevision·Level 수·등록부의
// 올린 자료가 달라졌을 때다. 컴포넌트를 옮기거나 값을 고친 것은 알 수 없으므로
// 편집 문서가 바뀌면 부르는 쪽이 Request한다. 도는 동안 바뀌면 끝난 뒤 한 번 더 돈다.
//
// 등록부가 자료를 기다리거나 provider가 읽을 에셋이 남았으면 세지 않고 앞선 수를 둔다. Level을 여는
// 동안 "모두 다시 구워야 함"이 잠깐 보이지 않게 한다.
//
// 사용 예(셸 — 프레임마다, 등록부의 UpdateValidity 뒤):
//   if (documentRevision != seen) { seen = documentRevision; counter.Request(); }
//   counter.Update(world, provider);
//   ShowMessage(counter.Count().Total());
//
// World를 바꾸면 Clear를 부른다. provider는 SetLightingValidityProvider로 걸려 있어야 한다. 게임
// 스레드 전용이다.
class ROCKS_IGNIS_API UnbuiltLightingCounter {
public:
    // Update 한 번에 보는 Actor의 기본 상한이다. 시간이 아니라 개수로 둔다.
    static constexpr uint32 DefaultActors = 256;

    UnbuiltLightingCounter() noexcept;

    UnbuiltLightingCounter(const UnbuiltLightingCounter&) = delete;
    UnbuiltLightingCounter& operator=(const UnbuiltLightingCounter&) = delete;

    // 다음 Update부터 다시 센다.
    void Request() noexcept {
        requested_ = true;
    }

    // 수를 0으로 하고 처음부터 센다(World를 바꿀 때).
    void Clear() noexcept;

    // Actor를 actors개까지 본다. World에 등록부가 없거나 설정이 forceNoPrecomputedLighting이면 수는
    // 0이다. 할당에 실패하면 앞선 수를 두고 다음 Update에 다시 해 본다.
    void Update(World& world, IgnisValidityProvider& provider,
                uint32 actors = DefaultActors) noexcept;

    // 바로 이어서 Update를 부르면 수가 달라질 수 있는지다(셸이 유휴 대기를 미룬다). 자료나 에셋을
    // 기다리는 동안은 거짓이다.
    bool IsCounting() const noexcept {
        return isSweeping_ || (requested_ && !isWaiting_);
    }

    // 마지막으로 다 센 수다.
    const UnbuiltLighting& Count() const noexcept {
        return count_;
    }

    // 끝까지 돌아 수를 바꾼 누적 횟수다(시험·진단).
    uint64 SweepCount() const noexcept {
        return sweepCount_;
    }

private:
    // 다시 세야 하는지 견주는 값이다.
    struct Seen {
        uint64 providerRevision = 0;
        uint64 lightRevision = 0;
        uint64 registrations = 0;
        uint32 registered = 0;
        uint32 levels = 0;

        bool operator==(const Seen& other) const noexcept = default;
    };

    static Seen ReadSeen(World& world, const IgnisValidityProvider& provider,
                         const LevelLightingRegistry& registry) noexcept;
    // 자료나 에셋을 기다려야 하는지다.
    static bool MustWait(const IgnisValidityProvider& provider,
                         const LevelLightingRegistry& registry) noexcept;
    // 돌 Actor를 적고 시작한다. 할당에 실패하면 거짓이다.
    bool Begin(World& world) noexcept;

    // 이번에 도는 Actor다. cursor_부터 남았다.
    Array<ObjectHandle> actors_;
    // 보고 있는 Actor의 컴포넌트다(할당을 다시 쓴다).
    Array<ObjectHandle> components_;
    usize cursor_ = 0;
    UnbuiltLighting sweeping_;
    UnbuiltLighting count_;
    Seen seen_;
    uint64 sweepCount_ = 0;
    bool forceVolumeLightmapsOnly_ = false;
    bool isSweeping_ = false;
    bool requested_ = true;
    bool isWaiting_ = false;
};

} // namespace rocks
