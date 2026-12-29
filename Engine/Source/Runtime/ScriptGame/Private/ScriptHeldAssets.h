#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ScriptProgram;

// 어느 패키지의 의존도 아닌 Sparks 클래스가 쓰는 하드 에셋을 상주시켜 쥔다(Docs/Design/
// SparksRelease.ko.md 4.1.1절): 레벨보다 먼저 만들어지는 WorldService와, 쿠킹하지 않은 레벨
// (Tryout)의 클래스다.
//
// 사용 예(ScriptGameSubsystem):
//   if (auto held = held_.Hold(assets.Manager(), program, classes); !held) { ... }
//   held_.Release();   // 엔진이 AssetManager를 끝내기 전
class ROCKS_SCRIPTGAME_API ScriptHeldAssets final {
public:
    explicit ScriptHeldAssets(Allocator& allocator) noexcept : leases_(allocator) {
    }

    ScriptHeldAssets(const ScriptHeldAssets&) = delete;
    ScriptHeldAssets& operator=(const ScriptHeldAssets&) = delete;

    // program의 모든 WorldService와 classes(엔진 클래스와 program에 없는 것은 건너뛴다)가 쓰는
    // 에셋을 동기로 올려, 앞서 쥔 것과 바꾼다. 동기 로드를 할 수 있는 자리에서 부른다
    // (AssetManager::CheckBlocking). 올리지 못한 에셋은 하나씩 Error 로그로 남기고 나머지를 쥐며,
    // 그 첫 오류를 돌려준다. 할당 실패면 앞서 쥔 것이 그대로다.
    Result<void> Hold(AssetManager& assets, const ScriptProgram& program,
                      Span<const TypeId> classes) noexcept;

    // Hold와 같되 WorldService의 것은 빼고 classes의 것만 쥔다.
    Result<void> HoldClasses(AssetManager& assets, const ScriptProgram& program,
                             Span<const TypeId> classes) noexcept;

    void Release() noexcept {
        leases_.Clear();
    }

    // 쥔 에셋 수다.
    usize Count() const noexcept {
        return leases_.Size();
    }

private:
    Result<void> Replace(AssetManager& assets, const ScriptProgram& program,
                         Span<const TypeId> classes, bool services) noexcept;

    Array<AssetLease> leases_;
};

} // namespace rocks
