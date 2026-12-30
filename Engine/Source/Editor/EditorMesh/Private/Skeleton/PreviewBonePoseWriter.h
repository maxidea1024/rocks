#pragma once

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

class SkeletonBonePose;

// 창의 본 자세(SkeletonBonePose)를 미리보기 컴포넌트에 옮긴다(Docs/Design/MeshEditor 17.13절 2).
// 자세의 이름은 names의 것이고 컴포넌트의 이름은 그 메시의 것이라 바꿔 넣는다. 메시에 없는 본은
// 건너뛴다. UI 스레드 전용이다.
//
// 사용 예:
//   PreviewBonePoseWriter writer(allocator, pose, names, {});
//   auto written = writer.Write(component);   // 프레임마다. 참이면 자세가 새로 구해졌다
class PreviewBonePoseWriter final {
public:
    // paused가 참을 돌려주는 동안에는 자세를 빼고 보인다(천을 칠하는 동안 — 비우면 멈추지 않는다).
    PreviewBonePoseWriter(Allocator& allocator, const SharedPtr<SkeletonBonePose>& pose,
                          NamePool& names, Delegate<bool()>&& paused) noexcept;

    PreviewBonePoseWriter(const PreviewBonePoseWriter&) = delete;
    PreviewBonePoseWriter& operator=(const PreviewBonePoseWriter&) = delete;

    // 앞에 넣은 뒤로 자세나 메시, 멈춤이 바뀌었으면 넣고 참이다. 오류: 이름 읽기의 오류, 할당
    // 실패. 실패하면 컴포넌트는 그대로이고 다음 Write가 다시 한다.
    Result<bool> Write(SkeletalMeshComponent& component) noexcept;

private:
    // mesh의 본 번호를 names의 이름으로 찾는 표를 채운다.
    Result<void> ReadBones(const SkinnedMeshShared& mesh) noexcept;

    Allocator& allocator_;
    SharedPtr<SkeletonBonePose> pose_;
    NamePool& names_;
    Delegate<bool()> paused_;
    // names_의 이름마다 bonesGeneration_ 메시의 본 번호다.
    HashMap<Name, uint32> bones_;
    uint64 bonesGeneration_ = 0;
    bool bonesRead_ = false;
    // 마지막으로 넣은 것이다.
    bool written_ = false;
    bool writtenPaused_ = false;
    uint64 writtenRevision_ = 0;
    uint64 writtenGeneration_ = 0;
    // 컴포넌트가 새로 만들어졌는지 가린다.
    usize writtenCount_ = 0;
};

} // namespace rocks::editor
