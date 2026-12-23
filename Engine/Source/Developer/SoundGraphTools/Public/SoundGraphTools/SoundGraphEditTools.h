#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectAccessContext.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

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
namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::nodegraph {

class GraphIdSource;

} // namespace rocks::nodegraph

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

// RefreshSoundGraphPatchNodes가 센 호출 노드 수다.
struct SoundPatchRefreshResult {
    // 사본을 바꾼 노드(정리 명령 뒤 SetNodeProperties 명령 하나씩)다.
    uint32 updated = 0;
    // 사본이 이미 실제 interface와 같은 노드다.
    uint32 unchanged = 0;
    // Patch를 찾지 못한 노드(id 0·공급자에 없음·속성을 읽을 수 없음)다 — 그대로 둔다.
    uint32 missing = 0;
    // Patch interface에 문제가 있어(SoundPatchInterfaceProblem — 평탄화 실패면 핀이 빈다) 적용하지
    // 않은 노드다 — 핀이 모두 고아 핀으로 밀려나지 않게 그대로 둔다.
    uint32 skipped = 0;
};

// 문서(모든 그래프 — 하위 그래프 포함)의 `Sound.Patch` 노드 사본(SoundPatchProperties inputs·
// outputs)을 Patch 문서의 실제 interface(CollectSoundGraphPatchInterface 순서 — 이름·타입)로 바꾸는
// SetNodeProperties 명령을 list에 더한다(UE interface 자동 갱신 대응 — 3.57.46절 f9b3). 사라진 핀의
// 간선·기본값은 mutator가 고아 핀으로 남긴다(NodeGraph 고아 핀 규칙). 키는 같고 방향·타입이 바뀐
// 핀은 그 앞에 정리 명령을 더한다 — 그 핀의 간선 Disconnect·기본값 ResetInputDefault, 방향·마지막
// 타입이 새 핀과 다른 같은 키 고아 핀 RemoveRetainedPin(UE도 맞지 않는 연결·값을 버린다). 같음은
// 뜻으로 본다(지금 핀 목록이 interface와 키·방향·타입이 차례로 같으면 unchanged). 속성 Record는
// registry의 struct 저장(SaveStructRecord)으로 쓴다. 공급자 문서의 Name은 names와 같은 pool이어야
// 한다.
// 오류: interface 모으기·Record 쓰기·할당 오류(공급자 문서에 주 그래프 없음은 skipped로 센다).
ROCKS_SOUNDGRAPHTOOLS_API Result<void> RefreshSoundGraphPatchNodes(
    const nodegraph::GraphReadView& view, const SoundGraphPatchProvider& provider,
    const SoundGraphCatalog& catalog, NamePool& names, ObjectRegistry& registry,
    const ObjectAccessContext& access, Allocator& allocator, nodegraph::GraphCommandList& list,
    SoundPatchRefreshResult& result) noexcept;

// node가 Patch 노드면 참이고 patch에 부르는 SoundGraphPatch 에셋 id를 둔다(고르지 않았거나 속성을
// 읽을 수 없으면 0). 다른 노드면 거짓이고 patch는 0이다. 오류: 할당 실패.
//
// 사용 예:
//   Guid patch{};
//   auto called = ReadSoundPatchNode(node, nodes.Catalog(), allocator, patch);
//   if (called && called.Value()) { OpenAsset(AssetId{patch}); }
ROCKS_SOUNDGRAPHTOOLS_API Result<bool> ReadSoundPatchNode(const nodegraph::GraphNode& node,
                                                          const SoundGraphCatalog& catalog,
                                                          Allocator& allocator,
                                                          Guid& patch) noexcept;

// Randomizer 문서의 clip 하나다(SoundClip 에셋 id와 채널 수).
struct SoundRandomizerClip {
    Guid clip{};
    uint32 channels = 1;
};

// Randomizer 문서 선택이다(UE FMetaSoundRandomizerTemplate 대응).
struct SoundRandomizerOptions {
    // 참이면 Clip Player On Finished → 출력 On Finished, 거짓이면 Clip Player Loop 기본값 참이다.
    // 에셋 oneShot 값은 호출자가 맞춘다.
    bool oneShot = false;
    Span<const SoundRandomizerClip> clips;
    // 반음 범위다(MinSoundRandomizerPitch·MaxSoundRandomizerPitch로 자르고 min·max 순서를
    // 바로잡는다).
    float pitchMin = -3.0f;
    float pitchMax = 3.0f;
};

// Randomizer pitch 반음 한도다(UE 속성 ClampMin·ClampMax).
inline constexpr float MinSoundRandomizerPitch = -36.0f;
inline constexpr float MaxSoundRandomizerPitch = 36.0f;

// ConfigureSoundGraphRandomizer 결과다.
struct SoundRandomizerResult {
    // 고른 출력 채널 수(1·2·4·6·8 — clip이 없거나 모르는 채널 수면 1)다.
    uint32 channels = 1;
    // clip 최대 채널 수가 형식이 아니라 Mono로 만들었다(UE와 같은 Warning — 호출자가 알린다).
    bool unknownChannels = false;
};

// 주 그래프 graph의 노드를 모두 빼고(접힌 하위 그래프는 연쇄로, 주인 노드가 없는 다른 그래프는
// RemoveGraph로) UE Randomizer template과 같은 문서를 만드는 명령을 list에 더한다(3.57.46절 f9b4):
// 입력 `Sounds`(ClipArray, 기본값 clips), OnPlay → `Sound.ArrayRandomGet.Clip` Next,
// `Sound.Random.Float`(Min·Max = pitch, trigger 간선 없음 — 재생마다 처음 한 번) → Clip Player
// Pitch Shift, Random Get On Next → Play·Value → Clip, Clip Player 변형·출력 형식은 clip 최대 채널
// 수, oneShot이면 On Finished를 출력에, 아니면 Loop 기본값 참. clip이 없거나 최대 채널 수가 0이면
// OnPlay·Mono 출력만 둔다(UE MaxNumChannels <= 0). 배치는 UE 값(OnPlay (−500, 0), Sounds (−500,
// 250), Random Get (0, 0), Pitch (250, 400), Clip Player (500, 0))이고 출력 노드는 (1000, 0)이다.
// 바깥 clip 표(Hard 참조)는 호출자가 문서에서 맞춘다 (CollectSoundGraphClipIds). 노드 id는 ids가
// 낸다. 오류: graph 없음 NotFound, graph가 주 그래프가 아님 InvalidArgument, 노드 종류가 등록되지
// 않음 NotFound, Record 쓰기·id·할당 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<void> ConfigureSoundGraphRandomizer(
    const nodegraph::GraphReadView& view, Guid graph, const SoundRandomizerOptions& options,
    NamePool& names, ObjectRegistry& registry, const ObjectAccessContext& access,
    nodegraph::GraphIdSource& ids, Allocator& allocator, nodegraph::GraphCommandList& list,
    SoundRandomizerResult& result) noexcept;

} // namespace rocks::soundgraph
