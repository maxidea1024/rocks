#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// SoundGraph 편집 도우미다(Docs/Design/AudioSystem 3.57.46절 f9b). 도우미는 문서를 바로 바꾸지 않고
// 명령을 list에 더한다 — 호출자가 GraphMutator::Execute 한 번으로 적용한다(undo 한 단위, 다른
// 명령과 묶을 수 있다).
//
// 사용 예(Patch 호출 노드 출력을 문서 출력 노드에 형식대로 잇기):
//   nodegraph::GraphCommandList list(allocator);
//   auto added = ConnectSoundGraphFormats(mutator.View(), graph, call, output, catalog, names,
//                                         allocator, list);
//   if (added && added.Value() > 0) { (void)mutator.Execute(source, mutator.Revision(), list); }
//
// 스레드: 문서 소유 lane이다(view·names를 읽고 쓴다).
namespace rocks::soundgraph {

// from 노드의 출력 형식 채널을 to 노드의 입력 형식 채널에 잇는 Connect 명령을 list에 더하고 그
// 수를 돌려준다(UE MetaSound interface 결합 대응 — 3.57.46절 f9b2).
// - 출력 형식: Patch 호출 노드의 `Out i`(Audio 출력 핀 수가 채널 수 1·2·4·6·8), 입력 형식 노드
//   `Sound.InputFormat.*`의 `In i`.
// - 입력 형식: Patch 호출 노드의 `In i`(Audio 입력 핀 수), 문서 출력 노드 `Sound.Output.*`의
//   `Out i`.
// - 결합은 UE 결합 표(MetasoundInputFormatInterfaces.cpp CreateBindings)와 같다 — 받는 채널마다
//   같은 스피커 위치의 보내는 채널을 잇는다(Mono는 Front Left, Stereo는 Front Left·Right로 본다 —
//   Mono → Stereo는 왼쪽만, 7.1 → Quad는 앞·옆 넷).
// - 받는 핀에 다른 간선이 있으면 바꾼다(UE bReplaceExistingConnections 기본 참 — Connect가 바꾸기로
//   판정한다). 같은 간선이 이미 있으면 그 채널은 더하지 않는다.
// 오류: graph·노드 없음 NotFound, from에 출력 형식·to에 입력 형식이 없음(채널 수가 형식이 아님
// 포함) InvalidArgument, 핀 목록·intern·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<uint32>
ConnectSoundGraphFormats(const nodegraph::GraphReadView& view, Guid graph, Guid from, Guid to,
                         const SoundGraphCatalog& catalog, NamePool& names, Allocator& allocator,
                         nodegraph::GraphCommandList& list) noexcept;

} // namespace rocks::soundgraph
