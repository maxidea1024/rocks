#pragma once

#include <Base/Guid.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphReferences.h>

// SoundGraph 에셋 편집·쿠킹 도우미다(Docs/Design/AudioSystem 3.57.18절).
//
// - clip 표: 에셋 clips(SoundClip 하드 참조)가 프로그램 clip 표다. 편집 도구는 문서가 쓰는 clip id
//   집합(CollectSoundGraphClipIds)으로 clips를 맞추고, 컴파일은 clips의 id
//   순서(SoundGraphClipTableIds)를 쓴다. 모듈레이션·신호 버스·WaveTable bank 표도 같다.
// - 컴파일: CompileSoundGraphAsset이 문서를 clips 표로 컴파일하고 프로그램 byte를 쓴다(편집 도구는
//   SetProgramBytes·program bulk로, 쿠킹 처리기는 쿠킹 bulk로 싣는다).
//
// 사용 예(편집 도구 — 문서를 바꾼 뒤):
//   Array<Guid> used(allocator);
//   CollectSoundGraphClipIds(asset.document, allocator, used);   // clips를 이 집합으로 맞춘다
//   auto compiled = CompileSoundGraphAsset(asset, registry, access, nodes, allocator, diagnostics,
//                                          bytes);
//
// 스레드: 에셋 객체 Registry의 소유 스레드다.
namespace rocks::soundgraph {

struct SoundGraphProbeTable;

// 문서가 쓰는 SoundClip 에셋 id 집합(id 순, 중복 없음, 0 제외)을 out에 채운다(out은 먼저 비운다).
// Clip 값은 입력 기본값(SoundPinValue.clipAsset)과 Clip 입력 노드 기본값
// (SoundGraphInputProperties.clipAsset), Clip 변수 처음 값(SoundVariableProperties.clipAsset), Clip
// 상수(SoundConstantProperties), 각 Record의 Clip 배열 원소(arrayValue)다. 다른 schema의 Record는
// 보지 않는다. patches가 있으면 문서가 부르는 Patch 문서(중첩 포함, 찾지 못한 Patch는 건너뜀 —
// 컴파일이 MissingPatch로 진단한다)의 값도 모은다(3.57.46절 — Patch의 clip은 바깥 그래프 표에
// 든다). 모듈레이션·신호 버스 모으기도 같다. 오류: Record 손상(그 Record의 오류), 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphClipIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                         Array<Guid>& out,
                         const SoundGraphPatchProvider* patches = nullptr) noexcept;

// 문서가 쓰는 WaveTableBank 에셋 id 집합(id 순, 중복 없음, 0 제외)을 out에 채운다(먼저 비운다 —
// 3.57.47절 f10d2). 편집 도구는 이 집합으로 waveTableBanks를 맞춘다. 값은 Clip과 같은 Record의
// waveTableBankAsset(값 칸과 arrayValue 원소)이고 patches 규칙도 Clip과 같다. 오류: Record 손상,
// 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphWaveTableBankIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                                  Array<Guid>& out,
                                  const SoundGraphPatchProvider* patches = nullptr) noexcept;

// asset.waveTableBanks가 가리키는 에셋 id를 그 순서로 채운다(먼저 비운다). 오류: 객체를 찾지 못함·
// 대표 에셋이 아님(id 0) InvalidArgument, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
SoundGraphWaveTableBankTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                                const ObjectAccessContext& access, Array<Guid>& out) noexcept;

// asset.clips가 가리키는 SoundClip의 에셋 id를 그 순서로 out에 채운다(out은 먼저 비운다). 오류:
// clip 객체를 찾지 못함·대표 에셋이 아님(id 0) InvalidArgument, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void> SoundGraphClipTableIds(const SoundGraph& asset,
                                                              ObjectRegistry& registry,
                                                              const ObjectAccessContext& access,
                                                              Array<Guid>& out) noexcept;

// 문서가 쓰는 ControlModulator 에셋 id 집합과 ControlParameter 에셋 id 집합(각각 id 순, 중복 없음,
// 0 제외)을 채운다(둘 다 먼저 비운다 — 3.57.44절 f7c). 편집 도구는 이 집합으로 modulators·
// modulationParameters를 맞춘다. 값은 SoundModulatorProperties·SoundMixModulatorsProperties다.
// 오류: Record 손상, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphModulationIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                               Array<Guid>& modulators, Array<Guid>& parameters,
                               const SoundGraphPatchProvider* patches = nullptr) noexcept;

// asset.modulators·modulationParameters가 가리키는 에셋 id를 그 순서로 채운다(둘 다 먼저 비운다).
// 오류: 객체를 찾지 못함·대표 에셋이 아님(id 0) InvalidArgument, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
SoundGraphModulationTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                             const ObjectAccessContext& access, Array<Guid>& modulators,
                             Array<Guid>& parameters) noexcept;

// 문서가 쓰는 SignalBus 에셋 id 집합(id 순, 중복 없음, 0 제외 — SoundSignalBusProperties)을 out에
// 채운다(먼저 비운다 — 3.57.44절 f7d). 오류: Record 손상, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphSignalBusIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                              Array<Guid>& out,
                              const SoundGraphPatchProvider* patches = nullptr) noexcept;

// asset.signalBuses가 가리키는 에셋 id를 그 순서로 채운다(먼저 비운다). 오류: 객체를 찾지 못함·대표
// 에셋이 아님(id 0) InvalidArgument, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
SoundGraphSignalBusTableIds(const SoundGraph& asset, ObjectRegistry& registry,
                            const ObjectAccessContext& access, Array<Guid>& out) noexcept;

#if ROCKS_WITH_EDITOR_DATA

// asset 문서를 에셋 표(clips·modulators·modulationParameters·signalBuses·waveTableBanks)로
// 컴파일해 프로그램 byte를 bytes에 쓴다(bytes는 먼저 비운다). 진단은
// diagnostics 끝에 더한다. patches는 Patch 노드가 부르는 문서 공급자다(3.57.46절 — null이면 Patch
// 노드는 MissingPatch). stripEditorOnly가 거짓(편집용 컴파일)이면 노드 키를 남긴다(3.60b절 — 재생
// 중 교체가 상태를 잇는다). probes가 있으면 출력 핀의 출처를 채운다(CompileSoundGraph). 오류: 표
// 오류(SoundGraph*TableIds), 컴파일 오류(CompileSoundGraph — 문서 오류 InvalidArgument), 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraphAsset(const SoundGraph& asset, ObjectRegistry& registry,
                       const ObjectAccessContext& access, const SoundGraphNodeRegistry& nodes,
                       Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                       Array<uint8>& bytes, bool stripEditorOnly = false,
                       const SoundGraphPatchProvider* patches = nullptr,
                       SoundGraphProbeTable* probes = nullptr) noexcept;

// document를 주어진 테이블로 편집용(노드 키를 남김) 컴파일해 프로그램 byte를 bytes에 쓴다(먼저
// 비운다). asset은 진단에 적는 에셋 id다. 에셋 객체와 그 배열을 읽지 않으므로, 재생 중인 스냅숏의
// 테이블 그대로 편집한 문서만 다시 만들 때 쓴다(3.60b.3절). 문서가 테이블에 없는 에셋을 쓰면
// 진단이다. 오류: 컴파일 오류(CompileSoundGraph — 문서 오류 InvalidArgument), 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraphDocument(const nodegraph::GraphDocument& document, Guid asset,
                          const SoundGraphReferenceIds& tables, const SoundGraphNodeRegistry& nodes,
                          Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                          Array<uint8>& bytes, const SoundGraphPatchProvider* patches = nullptr,
                          SoundGraphProbeTable* probes = nullptr) noexcept;

#endif

} // namespace rocks::soundgraph
