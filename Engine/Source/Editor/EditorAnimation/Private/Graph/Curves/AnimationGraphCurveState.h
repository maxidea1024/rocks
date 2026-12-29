#pragma once

#include "AnimationGraphCurve.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphPoseWatching;
class AnimationGraphPreview;
class EditorAssetSession;

// Curves 탭이 보일 커브들과 그 값이다(Docs/Design/AnimationGraph 27.6절): 그래프의 스켈레톤과
// 캐릭터의 메시가 가진 커브, 캐릭터가 낸 적이 있는 커브, 덮은 커브. 덮은 값은 미리 보기의 것이다.
// 캐릭터의 결과 대신 지켜보는 노드 하나의 자세를 보일 수 있다(28.7절).
//
// 사용 예(탭의 내용):
//   (void)state.Start({.preview = preview, .watching = watching, .assets = assets,
//                      .object = graph});
//   if (state.NeedsUpdate()) { state.Update(); }   // 탭이 보이는 프레임마다
//   for (const AnimationGraphCurve& curve : state.Curves()) { ... }
//   state.Stop();                                  // 미리 보기를 놓기 전
//
// UI 스레드 전용이다.
class AnimationGraphCurveState final {
public:
    struct Args {
        SharedPtr<AnimationGraphPreview> preview{};
        // 창이 먼저 멈춰도 된다. 그러면 지켜보는 것이 없다.
        SharedPtr<AnimationGraphPoseWatching> watching{};
        EditorAssetSession* assets = nullptr;
        // 그래프 객체다.
        ObjectHandle object{};
    };

    explicit AnimationGraphCurveState(Allocator& allocator) noexcept;
    ~AnimationGraphCurveState() noexcept;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(Args&& args) noexcept;
    // 여러 번 불러도 된다. 뒤로는 커브가 없다.
    void Stop() noexcept;

    // 마지막 Update 뒤에 캐릭터가 진행했거나, 덮은 것이나 스켈레톤이 바뀌었는지다.
    bool NeedsUpdate() const noexcept;
    void Update() noexcept;

    // 이름 순서다. 다음 Update까지 유효하다.
    const Array<AnimationGraphCurve>& Curves() const noexcept {
        return curves_;
    }

    const AnimationGraphCurve* Find(Name curve) const noexcept;

    // 커브들이나 그 설정이 바뀔 때마다 커진다. 값만 바뀌면 그대로다.
    uint64 ListRevision() const noexcept {
        return listRevision_;
    }

    // 값을 덮을 수 있는지다. 다른 캐릭터를 따라 하거나 노드의 자세를 보이는 동안에는 거짓이다.
    bool CanOverride() const noexcept;
    // 덮은 값을 모두 풀 수 있는지다. 노드의 자세를 보이는 동안에도 풀 수 있다.
    bool CanRelease() const noexcept;

    // 캐릭터의 결과 대신 node의 자세를 보인다. 빈 id면 결과로 돌아온다. 지켜보지 않는 노드는
    // 고르지 않는다. 다음 Update부터 보인다.
    void ShowPose(Guid node) noexcept;
    // 보이는 노드다. 캐릭터의 결과면 비었다.
    Guid ShownPose() const noexcept {
        return pose_;
    }

    bool IsShowingPose() const noexcept {
        return !(pose_ == Guid{});
    }

    // 보이던 노드를 더는 지켜보지 않거나 노드가 지워졌으면 결과로 돌아온다. 탭이 가려져 있어도
    // 프레임마다 부른다. 그래야 지웠다가 되살린 노드가 다시 골라지지 않는다.
    void DropLostPose() noexcept;

    // Stop까지만 있다.
    AnimationGraphPreview* Preview() const noexcept {
        return args_.preview.Get();
    }

private:
    // 마지막 Update가 본 것이다.
    struct Seen {
        AssetId skeleton{};
        uint64 skeletonGeneration = 0;
        uint64 advances = 0;
        uint64 overrides = 0;
        // 보이는 노드와 그 자세의 번호다.
        Guid pose{};
        uint64 poseRevision = 0;
        bool isFollowing = false;

        bool operator==(const Seen&) const noexcept = default;
    };

    // 이름 하나와 그 설정이다.
    struct Source {
        Name name{};
        bool isMorphTarget = false;
        bool isMaterial = false;
    };

    // 캐릭터나 고른 노드가 낸 값이다.
    struct Reading {
        Name name{};
        float value = 0.0f;
        // 덮지 않은 것이다.
        bool isAnimated = false;
    };

    Seen Look() const noexcept;
    bool IsWatched(Guid node) const noexcept;
    // 그래프의 스켈레톤의 커브를 다시 읽는다.
    void ReadSkeleton(const Seen& now) noexcept;
    // 보이는 캐릭터의 메시와 커브를 읽는다.
    void ReadCharacter() noexcept;
    Result<void> ReadMesh(const SkinnedMeshShared& shared, NamePool& names,
                          NamePool& documentNames) noexcept;
    Result<void> ReadValues(const SkeletalMeshComponent& mesh, NamePool& names,
                            NamePool& documentNames) noexcept;
    // 보이는 노드의 커브를 읽는다. 자세가 없으면 비었다.
    Result<void> ReadPose() noexcept;
    // 읽은 값을 커브들에 옮기고 처음 낸 커브를 기억한다. 줄이 모자라거나 남으면 거짓이다.
    bool ShowValues() noexcept;
    // 커브들을 다시 모은다. 실패하면 앞의 것이 남는다.
    Result<void> Rebuild() noexcept;
    void Warn(const Result<void>& result, StringView action) noexcept;

    Allocator& allocator_;
    Args args_{};
    Array<Source> skeleton_;
    Array<Source> mesh_;
    // 캐릭터가 낸 적이 있는 커브다. 메시를 바꿔도 남고 스켈레톤을 바꾸면 비운다.
    Array<Name> emitted_;
    // 보이는 노드가 낸 적이 있는 커브다. 다른 것을 고르면 비운다.
    Array<Name> poseEmitted_;
    Array<Reading> readings_;
    Array<AnimationGraphCurve> curves_;
    HashMap<Name, uint32> indices_;
    HashMap<Name, uint32> serials_;
    Guid pose_{};
    Seen seen_{};
    uint64 meshGeneration_ = 0;
    uint64 listRevision_ = 1;
    // 같은 오류를 프레임마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode warned_ = ErrorCode::None;
    bool isStarted_ = false;
    // 보이는 메시가 이 그래프의 스켈레톤을 쓴다. 아니면 그 커브를 기억하지 않는다.
    bool isOwnSkeleton_ = false;
    bool isRead_ = false;
    bool isStale_ = true;
};

} // namespace rocks::editor
