#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphPromote.h>

// 사운드 에셋을 그래프나 핀에 놓는 명령이다(Docs/Design/AudioSystem 3.60a.8절 — UE MetaSound
// DroppedAssetsOnGraph·DroppedAssetsOnPin). 함수는 문서를 바꾸지 않고 명령을 list에 더한다. 부르는
// 쪽이 한 번에 실행한다.
//
// 사용 예(핀 위에 놓기):
//   const SoundGraphDroppedAssets dropped{SoundPinType::Clip, clips.View()};
//   auto judged = JudgeSoundGraphPinDrop(context, pin, dropped);
//   if (judged && TakesSoundGraphPinDrop(judged.Value())) {
//       auto made = DropSoundAssetsOnPin(context, pin, dropped, layout, ids, list);
//   }
//
// 스레드: 문서 소유 lane이다.
namespace rocks::soundgraph {

// 놓는 에셋들이다. 모두 한 타입이다.
struct SoundGraphDroppedAssets {
    // Clip이나 WaveTableBank다.
    SoundPinType type = SoundPinType::Clip;
    // 놓는 순서의 에셋 id다(하나 이상). 호출 동안 산다.
    Span<const Guid> assets;
};

// 핀 하나에 놓을 때의 판정이다.
enum class SoundGraphPinDrop : uint8 {
    // 핀 값으로 넣는다.
    SetValue,
    // 배열을 기본값으로 갖는 새 그래프 입력을 만들어 잇는다.
    ConnectInput,
    // 입력 핀이 아니거나 핀이 없다.
    NotInput,
    WrongType,
    // 여럿을 하나만 받는 핀에 놓았다.
    OneOnly,
    // 이어진 핀에 하나를 놓았다.
    Connected
};

inline bool TakesSoundGraphPinDrop(SoundGraphPinDrop drop) noexcept {
    return drop == SoundGraphPinDrop::SetValue || drop == SoundGraphPinDrop::ConnectInput;
}

// dropped를 받을 수 있는 노드 종류인지다: 그 타입(여럿이면 그 배열)의 입력 핀이 종류 서술에 있다.
// 노드 메뉴의 거르기에 쓴다. type은 domain(SoundGraphCatalog::Domain)에 등록된 종류다.
ROCKS_SOUNDGRAPHTOOLS_API bool
TakesSoundGraphAssets(const nodegraph::NodeTypeRegistry& registry, Name domain, Name type,
                      const SoundGraphDroppedAssets& dropped) noexcept;

// pin에 dropped를 놓을 때 할 일이다. 오류: 핀 목록을 읽을 수 없음, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<SoundGraphPinDrop>
JudgeSoundGraphPinDrop(const SoundGraphMemberEditContext& context, const SoundGraphPinRef& pin,
                       const SoundGraphDroppedAssets& dropped) noexcept;

// pin에 dropped를 놓는다. 여럿이면 이어져 있던 간선을 새 입력으로 바꾼다. 돌려주는 값은 새 입력
// 노드 id다(핀 값으로 넣었으면 0). 오류: 받지 않는 핀이면 InvalidArgument, 읽을 수 없는 멤버,
// id 발급·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
DropSoundAssetsOnPin(const SoundGraphMemberEditContext& context, const SoundGraphPinRef& pin,
                     const SoundGraphDroppedAssets& dropped,
                     const nodegraph::GraphDocumentLayout& layout, nodegraph::GraphIdSource& ids,
                     nodegraph::GraphCommandList& list) noexcept;

// type 노드를 spot에 놓고 dropped를 받는 첫 입력 핀에 넣는다. setValue면 핀 값으로 넣는다(하나일
// 때만). 아니면 dropped를 기본값으로 갖는 새 그래프 입력을 왼쪽에 만들어 잇는다. spot.pin은 보지
// 않는다. 돌려주는 값은 type 노드의 id다. 오류: 받는 핀이 없는 종류이거나 setValue인데 여럿이면
// InvalidArgument, 등록되지 않은 종류면 NotFound, 읽을 수 없는 멤버, id 발급·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
PlaceSoundAssetNode(const SoundGraphMemberEditContext& context, Name type,
                    const SoundGraphDroppedAssets& dropped, bool setValue,
                    const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                    nodegraph::GraphCommandList& list) noexcept;

// dropped를 기본값으로 갖는 그래프 입력을 spot에 만든다. 돌려주는 값은 새 노드 id다. 오류는
// AddSoundGraphMember와 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
PlaceSoundAssetInput(const SoundGraphMemberEditContext& context,
                     const SoundGraphDroppedAssets& dropped, const SoundGraphMemberSpot& spot,
                     nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& list) noexcept;

// patches를 부르는 노드를 spot부터 아래로 차례로 놓고 핀 사본을 채운다. Patch의 interface에 문제가
// 있으면 핀 없는 노드를 놓는다(컴파일이 진단한다). names는 문서의 이름 pool이다. 새 노드 id를
// created 끝에 더한다. 오류: provider에 없는 Patch NotFound, id 발급·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
PlaceSoundGraphPatches(const SoundGraphMemberEditContext& context, Span<const Guid> patches,
                       const SoundGraphPatchProvider& provider, NamePool& names,
                       const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                       nodegraph::GraphCommandList& list, Array<Guid>& created) noexcept;

} // namespace rocks::soundgraph
