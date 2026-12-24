#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// SoundGraph 문서 컴파일러다(Docs/Design/AudioSystem 3.57.4·3.57.17절). GraphDocument(도메인
// `Sound`)를 불변 SoundGraphProgram으로 옮긴다.
//
// 순서: 도메인 확인 → 문서 불변식 검사 → 하위 그래프 평탄화 → Patch 펼치기(3.57.46절 —
// `Sound.Patch` 노드 자리에 Patch 문서 사본, 경계는 출처 해석이 잇는다) → 종류 해석 → 가지치기(UE
// PruneNodesWithoutExternalDependency — 그래프 입력에서 닿거나 출력으로 닿는 노드와 그 출처만
// 남긴다) → 노드 id 순으로 빌더에 넣기(Reroute를 지나 출처를 찾고, 타입이 다르면 자동 변환 노드) →
// Build(위상 정렬·칸 배정).
//
// 사용 예:
//   GraphDiagnosticList diagnostics(allocator);
//   const SoundGraphCompileInput input{document, registry, catalog, names, clipIds, assetId};
//   auto program = CompileSoundGraph(input, allocator, diagnostics);
//   if (!program && program.Error() == ErrorCode::InvalidArgument) {
//       // diagnostics.items에 위치·코드가 있다
//   }
namespace rocks::soundgraph {

struct SoundGraphProbeTable;

// 컴파일 입력이다. 모두 컴파일 동안 살아 있어야 한다.
struct SoundGraphCompileInput {
    const nodegraph::GraphDocument& document;
    // 문서 검사·Reroute 판정에 쓴다(catalog가 등록되어 있어야 한다).
    const nodegraph::NodeTypeRegistry& registry;
    const SoundGraphCatalog& catalog;
    // 문서 Name의 pool이다(registry와 같은 pool).
    NamePool& names;
    // 프로그램 clip 표다(에셋 `clips`의 SoundClip 에셋 id, 그 순서 — 3.57.18절). 프로그램은 이
    // 순서의 PCM 없는 칸(AddClipSlot)을 갖고, 문서 Clip 값은 이 안 번호가 된다(없으면 진단
    // UnresolvedClip). 실행은 byte로 쓴 뒤 같은 순서의 PCM으로 읽는다(ReadSoundGraphProgram).
    Span<const Guid> clips;
    // 진단의 자산 id다.
    Guid asset;
    // 에디터 전용 노드(SoundDocumentNodeType.editorOnly — Debug Log)를 지운다(쿠킹 컴파일 —
    // 3.57.44절 f7a2). 그 노드로만 가던 출처도 빠지고 NodePruned는 지우지 않은 결과로만 낸다.
    bool stripEditorOnly = false;
    // 프로그램 모듈레이터 표·모듈레이션 매개변수 표다(에셋 `modulators`·`modulationParameters`의
    // 에셋 id, 그 순서 — 3.57.44절 f7c). 프로그램은 이 순서의 칸을 갖고 모듈레이션 노드 속성의 id는
    // 이 안 번호가 된다(없으면 진단 UnresolvedModulator, 한도를 넘으면 TooManyModulators).
    Span<const Guid> modulators;
    Span<const Guid> modulationParameters;
    // 프로그램 신호 버스 표다(에셋 `signalBuses`의 에셋 id, 그 순서 — 3.57.44절 f7d). 없는 id는
    // UnresolvedSignalBus, 한도를 넘으면 TooManySignalBuses다.
    Span<const Guid> signalBuses;
    // `Sound.Patch` 노드가 부르는 Patch 문서 공급자다(3.57.46절 — null이면 Patch 노드는
    // MissingPatch). Patch 안 clip·모듈레이터·신호 버스는 위 표에 있어야
    // 한다(CollectSoundGraph*Ids에 같은 공급자를 넘겨 모은다).
    const SoundGraphPatchProvider* patches = nullptr;
    // 프로그램 WaveTable bank 표다(에셋 `waveTableBanks`의 WaveTableBank 에셋 id, 그 순서 —
    // 3.57.47절 f10d2). 프로그램은 이 순서의 칸(AddWaveTableBankSlot)을 갖고 문서 WaveTableBank
    // 값은 이 안 번호가 된다(없으면 UnresolvedWaveTableBank, 한도를 넘으면 TooManyWaveTableBanks).
    Span<const Guid> waveTableBanks = {};
    // 런타임 노드마다 키를 남긴다(3.60b절 — 편집기 미리듣기가 재생 중 그래프를 바꿀 때 상태를 잇는
    // 짝). 쿠킹 컴파일은 끈다.
    bool keepNodeKeys = false;
};

// 문서를 프로그램으로 컴파일한다. 진단(Warning 포함)을 diagnostics 끝에 더한다. 오류: 문서
// 오류(Error 진단이 하나 이상 — 위치·코드는 diagnostics) InvalidArgument, catalog가 등록되지 않음
// NotFound, 이름 조회 오류, 할당 실패. probes가 있으면 성공했을 때 문서 출력 핀의 출처를 채운다
// (3.60b.4절 — 편집기의 값 표시, 프로그램은 probes가 없을 때와 같다). 실패하면 probes 내용은
// 정해지지 않는다. 같은 문서·같은 clip이면 같은 프로그램이다(결정적). 스레드:
// 어느 스레드든 된다(문서·registry·catalog를 읽기만 한다 — 등록 변경과 같이 돌리지 않는다).
ROCKS_SOUNDGRAPHTOOLS_API Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraph(const SoundGraphCompileInput& input, Allocator& allocator,
                  nodegraph::GraphDiagnosticList& diagnostics,
                  SoundGraphProbeTable* probes = nullptr) noexcept;

// input.document를 Patch로 검사한다(3.57.46절 — 편집기가 Patch를 저장·컴파일할 때). 같은 컴파일
// 경로를 Patch 모드로 돈다: 출력 노드는 선택(MissingOutput 없음), 입력은 각자 기본값, 출력 노드·값
// 출력은 빌더에 넣지 않는 결과(그 출처는 남김), 원본 전용 노드(OnPlay·StartTime·On Finished 연결)는
// SourceOnlyNode, interface 문제(이름 겹침 등)도 진단한다. 빌더는 순환·첫 오류만 확인하고
// 프로그램은 만들지 않는다(SoundGraphBuilder::Check). Patch 안 NodePruned는 여기서만 낸다. 표
// (clips 등)는 Patch 문서에서 모은 id를 넘긴다(CollectSoundGraph*Ids). 오류: CompileSoundGraph와
// 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CheckSoundGraphPatch(const SoundGraphCompileInput& input, Allocator& allocator,
                     nodegraph::GraphDiagnosticList& diagnostics) noexcept;

} // namespace rocks::soundgraph
