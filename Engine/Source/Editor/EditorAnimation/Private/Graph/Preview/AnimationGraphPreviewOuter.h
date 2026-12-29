#pragma once

#include "AnimationGraphOuterState.h"
#include "AnimationGraphPreviewLayers.h"
#include "AnimationGraphPreviewTree.h"
#include "AnimationGraphPreviewValues.h"

#include <AssetDatabase/EditorPackageStamp.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;
class EditCommands;
class EditDocument;

// 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphPreviewOuterArgs {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    // 그래프의 적용한 판을 읽는다. 없으면 열린 패키지를 읽는다.
    AppliedAssetReader* applied = nullptr;
    EditCommands* edits = nullptr;
    EditDocument* document = nullptr;
    // 창의 그래프다.
    AssetId asset{};
    ObjectHandle object{};
};

// 창의 그래프를 어느 그래프의 어느 Layer에 넣어 볼지다(Docs/Design/AnimationGraph 27.5절). 고른
// 것은 창의 에셋에 적힌다(previewOuterGraph, previewLayer). 바깥 그래프의 파라미터와 거기에 준 값,
// 거기서 고른 레이어도 여기에 있다. 다른 그래프를 고르면 비운다. 화면을 모른다.
//
// 사용 예:
//   (void)outer.Start({.packages = &packages, .nodes = &nodes, .edits = &edits, ...});
//   if (outer.NeedsRead()) { outer.Read(); }           // 프레임마다
//   (void)outer.ChooseGraph(hero);                     // 첫 Layer도 함께 고른다
//   if (outer.State() == AnimationGraphOuterState::Ready) { ... outer.Graph(), outer.Layer() ... }
//
// 스레드: UI 스레드 전용이다.
class AnimationGraphPreviewOuter final {
public:
    // 바깥 그래프마다 따로 있는 것이다.
    struct Content {
        explicit Content(Allocator& allocator) noexcept
            : values(allocator), layers(allocator, values), tree(allocator) {
        }

        AnimationGraphPreviewValues values;
        // values를 쓴다.
        AnimationGraphPreviewLayers layers;
        AnimationGraphPreviewTree tree;
    };

    explicit AnimationGraphPreviewOuter(Allocator& allocator) noexcept;
    ~AnimationGraphPreviewOuter() noexcept;

    AnimationGraphPreviewOuter(const AnimationGraphPreviewOuter&) = delete;
    AnimationGraphPreviewOuter& operator=(const AnimationGraphPreviewOuter&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const AnimationGraphPreviewOuterArgs& args) noexcept;
    // 재료를 놓는다. 그 뒤에는 고르는 일도 읽는 일도 하지 않는다.
    void Stop() noexcept;

    // 읽은 뒤 창의 에셋이나 바깥 그래프가 바뀌었는지다.
    bool NeedsRead() const noexcept;
    // 에셋에 적힌 것과 바깥 그래프를 읽고 다시 판정한다. 바깥 그래프의 패키지를 연다. 읽지 못하면
    // 로그를 남긴다.
    void Read() noexcept;

    AnimationGraphOuterState State() const noexcept {
        return state_;
    }

    // 에셋에 적힌 바깥 그래프다. 없으면 null이다.
    AssetId Graph() const noexcept {
        return graph_;
    }

    // 에셋에 적힌 Layer의 경로다("Upper/Aim"). 문서의 pool 것이다.
    Name Layer() const noexcept {
        return layer_;
    }

    // 고를 수 있는 Layer의 경로다. 순환이 될 것은 없다. 다음 Read까지 유효하다.
    Span<const Name> Layers() const noexcept {
        return choices_.View();
    }

    // Ready일 때 이 그래프가 들어가는 Layer의 묶음이다(Current()->tree.Groups()의 번호). 아니면
    // 0이다.
    uint32 LayerGroup() const noexcept {
        return layerGroup_;
    }

    // group이 LayerGroup을 둘러싼 묶음인지다. 거기에 다른 그래프를 끼우면 이 그래프의 자리가
    // 사라진다.
    bool IsAroundLayer(uint32 group) const noexcept;
    // Layer 노드의 핀이 이 그래프의 파라미터 name을 정하는지다. 준 값을 쓰지 않는다.
    bool HasPin(Name name) const noexcept;

    // 바깥 그래프의 것이다. 고른 적이 없으면 null이다. 다른 그래프를 고르면 새것이다.
    Content* Current() const noexcept {
        return content_.Get();
    }

    // 위의 것들이 바뀔 때마다 커진다. 처음은 0이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // --- 고르기. 실행 취소 한 단계다 ---

    // 에셋을 고칠 수 있는지다.
    bool CanEdit() const noexcept;
    // graph를 바깥 그래프로 고를 수 있는지다. 스켈레톤이 같고, 이 그래프가 부르지 않고, 이 에셋의
    // 마운트에서 참조할 수 있어야 한다.
    bool CanUse(AssetId graph) const noexcept;
    // 바깥 그래프를 적는다. null이면 혼자 재생한다. 지금 이름의 Layer가 그 그래프에 없으면 첫
    // Layer를 함께 적고, 하나도 없으면 비운다. 오류: 고칠 수 없음 PermissionDenied, 읽기와 편집의
    // 오류.
    Result<void> ChooseGraph(AssetId graph) noexcept;
    // Layer를 적는다. 오류: 고칠 수 없음 PermissionDenied, 편집의 오류.
    Result<void> ChooseLayer(Name layer) noexcept;

private:
    Result<UniquePtr<Content>> MakeContent(AssetId graph) const noexcept;
    // 패키지를 열고, 바뀐 것이 있으면 다시 읽는다. 오류: 패키지를 여는 오류.
    Result<void> ReadContent(Content& content, AssetId graph) noexcept;
    // 순환이 되지 않는 Layer의 경로를 묶음의 차례로 담는다. 오류: 할당 실패, 그래프의 부름을 읽지
    // 못함.
    Result<void> Collect(const AnimationGraphPreviewTree& tree, Array<Name>& out) const noexcept;
    // choices를 고를 수 있을 때 지금 적힌 것의 상태다. Ready면 group에 LayerGroup을 적는다.
    AnimationGraphOuterState Judge(Span<const Name> choices, uint32& group) const noexcept;
    void ReadSettings() noexcept;
    Result<void> Write(AssetId graph, Name layer) noexcept;

    Allocator& allocator_;
    AnimationGraphPreviewOuterArgs args_{};
    UniquePtr<Content> content_;
    // content_의 그래프다. 비운 뒤에도 남아, 같은 것을 다시 고르면 값이 돌아온다.
    AssetId contentGraph_{};
    AssetId graph_{};
    Name layer_{};
    Array<Name> choices_;
    AnimationGraphOuterState state_ = AnimationGraphOuterState::Alone;
    uint32 layerGroup_ = 0;
    // 마지막 Read가 본 창의 에셋이다.
    EditorPackageStamp seen_{};
    // 같은 오류를 읽을 때마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode openError_ = ErrorCode::None;
    // 오류가 난 때의 바깥 그래프다. 파일이 바뀔 때까지 다시 열지 않는다.
    EditorPackageStamp failed_{};
    uint64 revision_ = 0;
    uint64 reads_ = 0;
};

} // namespace rocks::editor
