#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 에셋에 적어 둔 미리 보기 메시를 쓰지 못한 까닭이다.
enum class AnimationPreviewMeshIssue : uint8 {
    None,
    // 그 id의 에셋이 없다.
    Missing,
    // 스켈레탈 메시가 아니다.
    NotSkeletalMesh,
    OtherSkeleton
};

// 고른 메시다. 맞는 것이 없으면 mesh가 빈 id다.
struct AnimationPreviewMeshPick {
    AssetId mesh{};
    AnimationPreviewMeshIssue issue = AnimationPreviewMeshIssue::None;
};

// 애니메이션 에셋의 스켈레톤을 쓰는 스켈레탈 메시를 찾는다(Docs/Design/AnimationGraph 23.4절). 닫힌
// 메시는 열지 않고 색인을 본다. 열린 메시는 저장하지 않은 스켈레톤을 본다. 색인에 없는 메시는 보지
// 않는다.
//
// 사용 예:
//   auto pick = AnimationPreviewMeshes::Find(packages, skeleton, graph.previewMesh.asset,
//   allocator); if (pick) { preview.ShowMesh(pick.Value().mesh); }
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewMeshes {
public:
    // 보일 메시를 고른다: own(에셋에 적어 둔 메시, 없으면 빈 id)이 맞으면 그것, 아니면 Collect의
    // 첫째. own을 쓰지 못하면 까닭을 issue에 적는다. skeleton이 빈 id면 메시도 없다. 오류: 색인이
    // 아직 없음 NotReady, 할당 실패.
    static Result<AnimationPreviewMeshPick> Find(EditorPackageSet& packages, AssetId skeleton,
                                                 AssetId own, Allocator& allocator) noexcept;

    // skeleton의 스켈레탈 메시를 모두 경로의 이름 순서로 out에 더한다. 대소문자는 가리지 않는다.
    // skeleton이 빈 id면 더하지 않는다. 오류: Find와 같다. 실패하면 out은 그대로다.
    static Result<void> Collect(EditorPackageSet& packages, AssetId skeleton,
                                Array<AssetId>& out) noexcept;

    // mesh가 있는 스켈레탈 메시인지다. 스켈레톤은 보지 않는다. 오류: 색인이 아직 없음 NotReady.
    static Result<AnimationPreviewMeshIssue> CheckMesh(EditorPackageSet& packages,
                                                       AssetId mesh) noexcept;

    // mesh를 skeleton의 미리 보기에 쓸 수 있는지다. 끌어 놓은 메시를 받을지 정할 때도 쓴다. 오류:
    // 색인이 아직 없음 NotReady.
    static Result<AnimationPreviewMeshIssue> Check(EditorPackageSet& packages, AssetId skeleton,
                                                   AssetId mesh) noexcept;
};

} // namespace rocks::editor
