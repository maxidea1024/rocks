#pragma once

#include "AnimationGraphLayerPlace.h"
#include "AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationGraphCallNodes.h>
#include <AssetDatabase/EditorPackageStamp.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class AnimationGraph;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphPreviewLayers;
class AppliedAssetReader;

// Preview Parameters의 줄 하나가 될 파라미터다.
struct AnimationGraphPreviewParameter {
    Name name;
    AnimationValueType type = AnimationValueType::Float;
    AnimationGraphValue defaultValue;
    Text toolTip;
    // 부르는 노드의 핀이 값을 정한다.
    bool isPin = false;
};

// 그래프 하나의 파라미터다. 부르는 노드마다 하나다.
struct AnimationGraphPreviewGroup {
    explicit AnimationGraphPreviewGroup(Allocator& allocator) noexcept
        : label(allocator), pins(allocator), parameters(allocator) {
    }

    // AnimationGraphPreviewValues의 묶음이다.
    uint32 scope = AnimationGraphPreviewValues::MainScope;
    // 바깥 묶음의 Groups() 번호다. 0번의 것은 뜻이 없다.
    uint32 parent = 0;
    // 부르는 노드의 이름이다. 0번은 비어 있다.
    String label;
    // 파라미터의 이름 앞에 붙는 경로다("Upper/Aim"). 0번은 비어 있다. 문서의 pool 것이다.
    Name path;
    // 부르는 노드다. 0번의 것은 뜻이 없다.
    AnimationGraphLayerPlace place;
    // 읽은 그래프와, 노드에 적힌 그래프다. Layer 노드에 다른 그래프를 골랐을 때만 다르다.
    AssetId graph;
    AssetId defaultGraph;
    // 다른 그래프를 골라 볼 수 있는 Layer 노드다.
    bool isLayer = false;
    // 고른 그래프가 이 노드를 둘러싼 그래프를 부른다. 기본 그래프를 읽었다.
    bool isRecursive = false;
    // 부르는 노드가 핀으로 낸 파라미터다. 읽은 그래프에 없는 것도 있을 수 있다.
    Array<Name> pins;
    // 에셋에 적힌 순서다.
    Array<AnimationGraphPreviewParameter> parameters;
    // 거짓이면 불린 그래프를 읽지 못했다.
    bool isReadable = true;
    // 보일 줄이 자기나 안쪽에 있는지다.
    bool isShown = false;
};

// 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphPreviewTreeArgs {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    // 부르는 그래프의 적용한 판을 읽는다. 없으면 열린 패키지를 읽는다.
    AppliedAssetReader* applied = nullptr;
    AnimationGraphPreviewValues* values = nullptr;
    // Layer 노드에 고른 그래프다. 없으면 모두 기본 그래프다.
    const AnimationGraphPreviewLayers* layers = nullptr;
    AssetId asset{};
    // 창의 그래프다. 비어 있으면 asset도 부르는 그래프처럼 적용한 판을 읽는다.
    ObjectHandle object{};
};

// Preview Parameters의 줄이 될 것을 문서에서 읽는다(Docs/Design/AnimationGraph 23.7절). 창의
// 그래프는 지금 문서를, 부르는 그래프는 캐릭터가 재생하는 적용한 판을 읽는다. Layer 노드에 고른
// 그래프가 있으면 기본 그래프 대신 그것을 읽는다. 읽으면서 값의 묶음과 이름 바꾸기를 따라가게
// 한다. 화면을 모르고, 패키지를 열지 않는다.
//
// 사용 예:
//   (void)tree.Start({.packages = &packages, .nodes = &nodes, ...});
//   if (tree.NeedsRead(checker.CheckCount() != 0)) {
//       tree.Read(checker.CheckCount() != 0);
//   }
//   for (const AnimationGraphPreviewGroup& group : tree.Groups()) { ... }
//
// 스레드: UI 스레드 전용이다.
class AnimationGraphPreviewTree final {
public:
    explicit AnimationGraphPreviewTree(Allocator& allocator) noexcept;
    ~AnimationGraphPreviewTree() noexcept;

    AnimationGraphPreviewTree(const AnimationGraphPreviewTree&) = delete;
    AnimationGraphPreviewTree& operator=(const AnimationGraphPreviewTree&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const AnimationGraphPreviewTreeArgs& args) noexcept;
    // 재료를 놓는다. 읽은 것은 남는다. 그 뒤 Read는 아무것도 하지 않는다.
    void Stop() noexcept;

    // 읽은 뒤 바뀐 것이 있는지다. readsCalls는 부르는 그래프의 패키지가 열렸는지다(첫 검사 뒤).
    bool NeedsRead(bool readsCalls) const noexcept;

    // 다시 읽는다. 할당에 실패하면 Error 로그를 남기고 앞의 것을 둔다. 다음 변경까지 되풀이하지
    // 않는다.
    void Read(bool readsCalls) noexcept;

    // 0번이 창의 그래프이고, 깊이 우선 차례다. 읽기 전에는 비어 있다. 다음 Read까지 유효하다.
    Span<const AnimationGraphPreviewGroup> Groups() const noexcept {
        return groups_.View();
    }

    // scope의 파라미터다. 없으면 null이다. 다음 Read까지 유효하다.
    const AnimationGraphPreviewParameter* Find(uint32 scope, Name name,
                                               AnimationValueType type) const noexcept;

    // 0번 그래프를 읽었고 컴파일한 적이 있으면 그 프로그램의 해시다.
    const Optional<ContentHash>& Program() const noexcept {
        return program_;
    }

    // place의 Layer 노드가 부르는 묶음의 Groups() 번호다. 없으면 0이다. 다음 Read까지 유효하다.
    uint32 FindLayer(const AnimationGraphLayerPlace& place) const noexcept;

    // 읽은 그래프들의 조건이 기다리는 전이 요청의 이름이다. 이름순이고 겹치지 않는다.
    Span<const String> TransitionNames() const noexcept {
        return transitions_.View();
    }

    // 줄의 구조(묶음, 이름, 타입, 핀 여부, 툴팁)가 바뀔 때마다 커진다. 처음은 0이다.
    uint64 ShapeRevision() const noexcept {
        return shapeRevision_;
    }

    // 다시 읽은 수다.
    uint64 ReadCount() const noexcept {
        return reads_;
    }

private:
    // 그래프 에셋을 본 때의 상태다.
    struct Seen {
        EditorPackageStamp stamp;
        bool isOpen = false;
    };

    // 읽은 그래프 에셋이다. 여러 노드가 부르면 한 번만 읽는다.
    struct Source {
        explicit Source(Allocator& allocator) noexcept
            : parameters(allocator), calls(allocator), transitions(allocator) {
        }

        AssetId asset;
        Array<AnimationGraphPreviewParameter> parameters;
        Array<AnimationGraphCallNode> calls;
        Array<String> transitions;
        // 컴파일한 프로그램의 해시다. 컴파일한 적이 없으면 비어 있다.
        Optional<ContentHash> program;
        bool isReadable = false;
    };

    // Read 한 번의 결과다. 모두 읽은 뒤에 바꾼다.
    struct Reading {
        explicit Reading(Allocator& allocator) noexcept
            : sources(allocator), groups(allocator), open(allocator) {
        }

        Array<Source> sources;
        Array<AnimationGraphPreviewGroup> groups;
        // 지금 읽는 묶음까지의 그래프다. 앞의 것이 뒤의 것을 부른다.
        Array<AssetId> open;
        bool readsCalls = false;
    };

    Seen Look(AssetId asset) const noexcept;
    // 0번 그래프의 지금 상태다.
    Seen LookOwn() const noexcept;
    Result<void> ReadAll(Reading& reading) noexcept;
    // asset을 읽은 것의 번호다. 처음이면 읽는다. 읽을 수 없는 그래프도 성공이다. 오류: 할당 실패.
    Result<uint32> Open(Reading& reading, AssetId asset) noexcept;
    Result<void> ReadSource(const AnimationGraph& graph, bool readsCalls,
                            Source& out) const noexcept;
    // 부르는 그래프의 적용한 판이다. 열려 있지 않으면 NotFound다.
    Result<ObjectHandle> FindApplied(AssetId asset) noexcept;
    // reading.groups의 마지막 묶음을 source의 것으로 채우고 안쪽 묶음을 더한다.
    Result<void> Fill(Reading& reading, uint32 source) noexcept;
    Result<void> AddCall(Reading& reading, uint32 parent,
                         const AnimationGraphCallNode& call) noexcept;
    // graph나 그것이 부르는 그래프가 지금 읽는 묶음을 둘러싼 것인지다. 오류: 할당 실패.
    Result<bool> CallsOpen(Reading& reading, AssetId graph) noexcept;
    Result<void> FollowNames(const AnimationGraphPreviewGroup& group) noexcept;
    Result<void> CollectTransitions(const Reading& reading, Array<String>& out) const noexcept;
    bool IsSameShape(Span<const AnimationGraphPreviewGroup> groups) const noexcept;

    Allocator& allocator_;
    AnimationGraphPreviewTreeArgs args_{};
    Array<AnimationGraphPreviewGroup> groups_;
    Array<String> transitions_;
    // 마지막 Read가 본 부르는 그래프들과 창의 그래프다.
    Array<Seen> seen_;
    Seen own_{};
    Optional<ContentHash> program_;
    uint64 shapeRevision_ = 0;
    // 마지막 Read가 본 AnimationGraphPreviewLayers::Revision이다.
    uint64 seenLayers_ = 0;
    uint64 reads_ = 0;
    bool readCalls_ = false;
};

} // namespace rocks::editor
