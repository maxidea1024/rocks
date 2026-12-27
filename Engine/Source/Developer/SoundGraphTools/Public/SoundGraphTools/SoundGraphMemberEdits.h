#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectAccessContext.h>
#include <SoundGraphTools/SoundGraphMembers.h>

// SoundGraph 멤버(입력·값 출력·변수)의 편집 명령이다(Docs/Design/AudioSystem 3.60a.7절). 함수는
// 문서를 바꾸지 않고 명령을 list에 더한다. 부르는 쪽이 한 번에 실행한다(되돌리기 한 번).
//
// 사용 예(이름 바꾸기):
//   SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
//   nodegraph::GraphCommandList list(allocator);
//   auto renamed = RenameSoundGraphMember(context, members.NodesOf(member), "Speed", list, reject);
//   if (renamed && list.Size() > 0) { (void)mutator.Execute(source, mutator.Revision(), list); }
//
// 스레드: 문서 소유 lane이다.
namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::nodegraph {

class GraphIdSource;
struct GraphFragment;

} // namespace rocks::nodegraph

namespace rocks::soundgraph {

// 멤버 이름의 최대 UTF-8 byte 수다. 편집에서만 막는다(이미 저장된 긴 이름은 읽는다).
inline constexpr usize MaxSoundGraphMemberNameBytes = 255;

// 이름을 받지 않은 까닭이다.
enum class SoundGraphMemberNameReject : uint8 {
    None,
    Empty,
    TooLong,
    // 같은 이름 공간의 다른 멤버가 쓴다(입력과 값 출력은 함께, 변수는 따로, 대소문자 무시).
    Taken,
    // Patch의 채널 핀 이름이다(In 0…, Out 0…).
    Reserved
};

// 편집 함수가 함께 쓰는 재료다. 가리키는 것은 호출 동안 산다.
struct SoundGraphMemberEditContext {
    const nodegraph::GraphReadView& view;
    const SoundGraphCatalog& catalog;
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Allocator& allocator;
    // 문서가 SoundGraphPatch의 것인지다.
    bool patch = false;
};

// 노드를 둘 자리다.
struct SoundGraphMemberSpot {
    Guid graph;
    // 그래프 좌표다(격자에 맞춘다).
    Vec2 position;
    // 배치다(핀에서 만들 때 노드 위치를 본다). null이면 보지 않는다.
    const nodegraph::GraphDocumentLayout* layout = nullptr;
    // 있으면 새 노드를 이 핀에 잇는다. 이을 수 없으면 노드만 둔다.
    Optional<nodegraph::GraphMenuPin> pin;
};

// nodes 멤버의 이름으로 text를 쓸 수 있는지다(이름 편집 중 검사). 자기 이름은 받는다. nodes가 비면
// kind의 새 멤버다. 오류: 읽을 수 없는 노드가 있음, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<SoundGraphMemberNameReject>
CheckSoundGraphMemberName(const SoundGraphMemberEditContext& context, SoundGraphMemberKind kind,
                          Span<const SoundGraphMemberNode> nodes, StringView text) noexcept;

// kind의 새 Float 멤버를 겹치지 않는 이름으로 만든다(UE 더하기 단추). 변수는 Get 노드이고, 이미
// 있는 변수에 잇지 않는다. 돌려주는 값은 새 노드 id다. 오류: 그래프 없음 InvalidArgument, id
// 발급·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
AddSoundGraphMember(const SoundGraphMemberEditContext& context, SoundGraphMemberKind kind,
                    const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                    nodegraph::GraphCommandList& list) noexcept;

// nodes의 이름을 text로 바꾼다. 같은 이름이면 명령이 없다. 오류: 받지 않는 이름은 InvalidArgument와
// reject, 노드가 없으면 NotFound, Record·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
RenameSoundGraphMember(const SoundGraphMemberEditContext& context,
                       Span<const SoundGraphMemberNode> nodes, StringView text,
                       nodegraph::GraphCommandList& list,
                       SoundGraphMemberNameReject& reject) noexcept;

// nodes와 그 간선을 지운다. 오류: 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
RemoveSoundGraphMember(Span<const SoundGraphMemberNode> nodes, Allocator& allocator,
                       nodegraph::GraphCommandList& list) noexcept;

// node의 속성을 복사하고 이름만 새로 정한 노드 하나를 만든다. 돌려주는 값은 새 노드 id다. 오류:
// 노드가 없으면 NotFound, 그 밖은 AddSoundGraphMember와 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
DuplicateSoundGraphMember(const SoundGraphMemberEditContext& context,
                          const SoundGraphMemberNode& node, const SoundGraphMemberSpot& spot,
                          nodegraph::GraphIdSource& ids,
                          nodegraph::GraphCommandList& list) noexcept;

// node 멤버의 노드를 spot에 하나 더 만든다(끌어 놓기). 입력은 role을 보지 않고, 변수는
// role(Get·Set· Get Delayed)의 노드다. 돌려주는 값은 새 노드 id다. 오류: 노드가 없으면 NotFound, 값
// 출력이거나 변수에 맞지 않는 role이면 InvalidArgument, 그 밖은 AddSoundGraphMember와 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
PlaceSoundGraphMember(const SoundGraphMemberEditContext& context, const SoundGraphMemberNode& node,
                      SoundDocumentRole role, const SoundGraphMemberSpot& spot,
                      nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& list) noexcept;

// 붙여 넣을 조각의 멤버 이름이 문서와 부딪치면 겹치지 않는 이름으로 바꾼다. 값 출력은 이름이 겹치면
// 늘 바꾼다. 입력과 변수는 문서의 같은 이름이 같은 종류·속성이면 그대로 두고(같은 멤버의 노드가
// 하나 더 생긴다) 다르면 바꾼다. 조각 안에서 한 멤버이던 노드들은 바꾼 뒤에도 한 멤버다. Patch의
// 채널 핀 이름도 바꾼다. 변수를 쓰는 노드는 하나뿐이라, 그 변수의 Set이 이미 있으면 조각의 Set을
// 간선과 함께 뺀다(UE와 같다). 조각의 하위 그래프(접힌 노드) 안의 멤버도 같다. 돌려주는 값은 뺀 Set
// 수다. 부르는 쪽이 사용자에게 알린다. 읽을 수 없는 조각 노드는 그대로 둔다(컴파일이 진단한다).
// 오류: 문서에 읽을 수 없는 멤버가 있음, Record·할당 오류. 실패하면 조각의 일부만 바뀌었을 수 있다.
//
// 사용 예(캔버스 붙여넣기):
//   canvas->SetOnPreparePaste(GraphCanvas::PreparePasteHandler::CreateLambda(
//       [&](nodegraph::GraphFragment& fragment) noexcept {
//           auto removed = PrepareSoundGraphPaste(context, fragment);
//           if (removed && removed.Value() > 0) { /* 알림 */ }
//       }));
ROCKS_SOUNDGRAPHTOOLS_API Result<uint32>
PrepareSoundGraphPaste(const SoundGraphMemberEditContext& context,
                       nodegraph::GraphFragment& fragment) noexcept;

} // namespace rocks::soundgraph
