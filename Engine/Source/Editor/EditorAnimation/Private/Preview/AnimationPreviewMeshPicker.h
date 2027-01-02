#pragma once

#include "AnimationPreviewMeshes.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AnimationPreview;
class EditorAssetSession;

// 보일 메시를 어떻게 정했는지다.
enum class AnimationPreviewMeshChoice : uint8 {
    // 색인을 기다린다.
    Waiting,
    // 에셋에 스켈레톤이 없다.
    NoSkeleton,
    // 스켈레톤이 같은 메시가 없다.
    NoMesh,
    Chosen
};

// 창 하나가 보일 메시를 정한다(Docs/Design/AnimationGraph 23.4절): 처음에는 에셋에 적어 둔 것이나
// 목록의 첫째이고, 그 뒤에는 사용자가 고른 것이다. 스켈레톤을 바꾸거나 메시가 쓸 수 없게 되면 다시
// 고르고, 보던 메시는 저절로 바꾸지 않는다.
//
// 스켈레톤을 가리지 않는 에셋이면(Args::anySkeleton) 에셋에 적힌 메시를 그대로 따라간다. 적힌 것이
// 바뀌면 화면도 바뀌고, 없거나 쓸 수 없으면 대신 고르지 않는다.
//
// 사용 예(창):
//   picker.Start({.assets = &assets, .preview = &preview, .notify = ...});
//   picker.Update(graph.skeleton.asset, graph.previewMesh.asset);   // 프레임마다
//   if (picker.CanShow(dropped)) { (void)picker.Choose(dropped); }
//   picker.Stop();
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewMeshPicker final {
public:
    // Stop까지 산다.
    struct Args {
        EditorAssetSession* assets = nullptr;
        AnimationPreview* preview = nullptr;
        // 에셋에 스켈레톤이 없다(AnimationPreviewAsset::anySkeleton).
        bool anySkeleton = false;
        // 적어 둔 메시를 쓰지 못한 까닭을 한 번 알린다.
        Delegate<void(Text&&)> notify{};
    };

    explicit AnimationPreviewMeshPicker(Allocator& allocator) noexcept;

    AnimationPreviewMeshPicker(const AnimationPreviewMeshPicker&) = delete;
    AnimationPreviewMeshPicker& operator=(const AnimationPreviewMeshPicker&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(Args&& args) noexcept;
    void Stop() noexcept;

    // 에셋의 지금 스켈레톤과 적어 둔 메시(own, 없으면 빈 id)에 맞춘다. 바뀐 것이 없으면 싸다. 이미
    // 고른 메시가 있으면 own이 바뀌어도 그대로다.
    void Update(AssetId skeleton, AssetId own) noexcept;

    // mesh를 지금 스켈레톤으로 보일 수 있는지다. 스켈레톤이 없으면 거짓이다. 스켈레톤을 가리지
    // 않으면 있는 스켈레탈 메시인지만 본다.
    bool CanShow(AssetId mesh) const noexcept;

    // 이 창에서만 mesh를 보인다. 오류: CanShow가 거짓 InvalidArgument, AnimationPreview::ShowMesh의
    // 오류(앞의 메시를 그대로 보인다).
    Result<void> Choose(AssetId mesh) noexcept;

    // 고른 메시다. Chosen이 아니면 빈 id다.
    AssetId Shown() const noexcept {
        return shown_;
    }

    AnimationPreviewMeshChoice State() const noexcept {
        return state_;
    }

    AssetId Skeleton() const noexcept {
        return skeleton_;
    }

private:
    void Find(AssetId own) noexcept;
    Result<AnimationPreviewMeshPick> Pick(AssetId own) const noexcept;
    bool IsShownUsable() const noexcept;
    // 메시를 바꾼다. 장면이 없으면 기억만 한다.
    Result<void> Show(AssetId mesh) noexcept;
    void Report(AssetId own, AnimationPreviewMeshIssue issue) noexcept;
    // 메시가 열려 있으면 그 편집 세대다(닫혀 있으면 0).
    uint64 ShownGeneration() const noexcept;

    Allocator& allocator_;
    Args args_{};
    AssetId skeleton_{};
    // 마지막으로 본, 에셋에 적힌 메시다.
    AssetId own_{};
    AssetId shown_{};
    AnimationPreviewMeshChoice state_ = AnimationPreviewMeshChoice::Waiting;
    // 마지막으로 본 색인과 메시의 세대다.
    uint64 revision_ = 0;
    uint64 generation_ = 0;
    // 마지막으로 알린 메시와 까닭이다. 같은 것을 되풀이해 알리지 않는다.
    AssetId reported_{};
    AnimationPreviewMeshIssue reportedIssue_ = AnimationPreviewMeshIssue::None;
};

} // namespace rocks::editor
