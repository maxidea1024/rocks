#pragma once

#include "AnimationCompositionPlace.h"
#include "AnimationCompositionPlayState.h"
#include "AnimationCompositionPreviewVersions.h"

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct AnimationCompositionShared;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

// 이번 프레임에 재생할 것이다.
struct AnimationCompositionPreviewRequest {
    // 재생할 에셋이다(AnimationAppliedEdits::ShownAsset). 비어 있으면 아무것도 하지 않는다.
    AssetId asset{};
    // 로드하지 못한 에셋을 다시 로드해 볼 때를 정한다. 둘 가운데 하나가 바뀌면 한 번 다시 부른다:
    // 미리 보기 에셋에 쓴 편집의 번호와, 에셋 DB의 번호.
    Optional<uint64> written;
    uint64 database = 0;
    // 문서의 편집을 모두 미리 보기 에셋에 썼는지다. 거짓이면 더 새 판이 올 것이다.
    bool isWritten = true;
    // 보일 줄의 항목 번호다. 없는 줄이면 첫 줄이다.
    uint32 track = 0;
    // viewport가 시간을 흘리는지다. 거짓이면 멈춘 것과 같다.
    bool isRealtime = true;
};

// 재생 상태를 캐릭터에 옮기고 캐릭터의 자리를 읽는다(Docs/Design/AnimationComposition 13.15.5절의
// 1·2·3·5번): 로드, 새 판, 새 재생의 시작, 방향과 멈춤, 보이는 슬롯, root motion. 진행은 부르는
// 쪽이 한다.
//
// 사용 예(AnimationPreview의 Drive):
//   auto prepared = player.Prepare(mesh, panel.NamesOf(mesh), request);
//   if (player.HasStarted()) { 캐릭터를 player.MovedTo(mesh, state.Place())에 놓는다; }
//   ...진행...
//   if (const auto place = player.Read(mesh)) { const bool isContinuous = state.See(*place); ... }
//
// 수명: state와 versions는 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationCompositionPreviewPlayer final {
public:
    AnimationCompositionPreviewPlayer(Allocator& allocator, AnimationCompositionPlayState& state,
                                      AnimationCompositionPreviewVersions& versions) noexcept
        : allocator_(allocator), state_(state), versions_(versions), tracks_(allocator),
          links_(allocator), ranges_(allocator) {
    }

    AnimationCompositionPreviewPlayer(const AnimationCompositionPreviewPlayer&) = delete;
    AnimationCompositionPreviewPlayer& operator=(const AnimationCompositionPreviewPlayer&) = delete;

    // 진행하기 전에 부른다. 새 판이 왔으면 상태에 주고, 옮길 자리가 있으면 새로 시작하고, 방향과
    // 멈춤을 맞춘다. names는 mesh가 쓰는 이름의 pool이고 메시를 로드하기 전이면 null이다. 오류:
    // 로드하거나 재생하지 못한 그 프레임에만 준다. 앞의 재생은 이어진다.
    Result<void> Prepare(SkeletalMeshComponent& mesh, NamePool* names,
                         const AnimationCompositionPreviewRequest& request) noexcept;

    // 마지막 Prepare가 재생을 새로 시작했는지다.
    bool HasStarted() const noexcept {
        return hasStarted_;
    }

    // 진행한 뒤의 자리다. 상태의 판을 재생하고 있지 않으면 비어 있다.
    Optional<AnimationCompositionPlace> Read(const SkeletalMeshComponent& mesh) const noexcept;

    // 길의 첫 섹션부터 place까지의 root motion이다(13.15.6절). 재생이 없으면 항등이다. 오류: 할당
    // 실패.
    Result<Transform> MovedTo(const SkeletalMeshComponent& mesh,
                              const AnimationCompositionPlace& place) noexcept;

    // --- 화면이 보는 것 ---
    // 캐릭터가 컴포지션의 자세를 보이고 있는지다. 새 판을 재생하지 못한 동안에는 앞의 판이다.
    bool IsShown() const noexcept {
        return isShown_;
    }

    // 에셋을 로드하지 못했거나 마지막 시작이 실패했는지다.
    bool HasFailed() const noexcept {
        return isLoadFailed_ || isPlayFailed_;
    }

    // 첫 줄의 클립에 root motion이 있는지다. 움직임은 첫 줄에서만 나온다.
    bool HasRootMotion() const noexcept {
        return hasRootMotion_;
    }

private:
    using Shared = SharedPtr<const AnimationCompositionShared>;

    Result<void> Load(SkeletalMeshComponent& mesh,
                      const AnimationCompositionPreviewRequest& request) noexcept;
    // 새 자료를 상태에 준다.
    Result<void> TakeContent(const SkeletalMeshComponent& mesh, NamePool& names,
                             const AnimationCompositionPreviewRequest& request) noexcept;
    Result<void> GiveContent(const Shared& content, NamePool& names, bool isWritten) noexcept;
    // 메시가 바뀌었거나 재생을 잃었으면 다시 시작하게 한다.
    void FollowPlayback(const SkeletalMeshComponent& mesh) noexcept;
    // 상태의 방향과 멈춤을 재생에 준다.
    Result<void> GiveMotion(SkeletalMeshComponent& mesh, bool isRealtime) noexcept;
    // 에셋과 길이 다르게 잇는 섹션을 links_에 적는다.
    Result<void> ReadLinks() noexcept;
    Result<void> Start(SkeletalMeshComponent& mesh, AssetId asset, uint32 track) noexcept;
    // content_에서 track의 줄이 쓰는 슬롯이다.
    Name SlotOf(uint32 track) const noexcept;

    // 상태가 아는 판을 재생하고 있는지다.
    bool PlaysContent() const noexcept {
        return !handle_.IsNull() && playing_ && playing_ == content_;
    }

    Allocator& allocator_;
    AnimationCompositionPlayState& state_;
    AnimationCompositionPreviewVersions& versions_;

    // 마지막으로 로드를 부른 때의 것이다.
    AssetId asked_{};
    Optional<uint64> askedWritten_;
    uint64 askedDatabase_ = 0;

    // 마지막으로 본 자료, 상태에 준 자료, 재생하는 자료다. 앞의 둘은 받아들이지 못한 자료면 다르다.
    Shared seen_;
    Shared content_;
    Shared playing_;
    // content_의 줄마다의 항목 번호다. 짝지은 판이 없으면 비어 있다.
    Array<uint32> tracks_;

    AnimationCompositionHandle handle_{};
    // 견주기만 한다.
    const SkinnedMeshShared* shownMesh_ = nullptr;
    Array<AnimationCompositionLink> links_;
    Array<AnimationCompositionRange> ranges_;
    bool hasStarted_ = false;
    bool isShown_ = false;
    bool isLoadFailed_ = false;
    bool isPlayFailed_ = false;
    bool hasRootMotion_ = false;
};

} // namespace rocks::editor
