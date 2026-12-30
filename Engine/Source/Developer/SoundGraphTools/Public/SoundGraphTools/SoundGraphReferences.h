#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// SoundGraph의 참조 테이블 맞춤이다(Docs/Design/AudioSystem 3.60a.3절 — 머티리얼의
// SyncMaterialReferences와 같은 자리). 문서는 clip·WaveTable bank·모듈레이터·모듈레이션
// 매개변수·신호 버스를 Guid로 적고, 컴파일은 에셋의 하드 참조 배열 다섯(clips·waveTableBanks·
// modulators·modulationParameters·signalBuses)의 순서를 번호로 쓴다. 문서가 새 에셋을 쓰면 배열을
// 맞춰야 컴파일된다.
//
// 배열은 문서에서 나오는 값이다. 여기 함수는 패키지를 dirty로 만들지 않고 편집 기록에도 남기지
// 않는다.
//
// 사용 예(저장 전 hook — 맞춘 배열을 저장에 싣는다):
//   uint64 opens = 0;
//   EditorDependencyOpener opener(packages, opens);
//   bool changed = false;
//   auto synced = SyncSoundGraphReferences({.registry = &packages.Registry(),
//                                           .access = packages.Access(),
//                                           .opener = &opener,
//                                           .index = packages.Index()},
//                                          graph, changed);
//
// 사용 예(미리듣기 — 열린 그래프를 빌려 쓰고 되돌린다):
//   SoundGraphReferenceTables saved(allocator);
//   (void)ReadSoundGraphReferences(registry, access, graph, saved);
//   (void)SyncSoundGraphReferences(context, graph, changed);
//   ...                                       // 컴파일하고 스냅숏을 만든다
//   (void)WriteSoundGraphReferences(registry, access, graph, saved, changed);
//
// 스레드: 에셋 객체 Registry의 소유 스레드다.
namespace rocks {

class AssetIndex;
class CookDependencyOpener;
class ObjectRegistry;
class SoundGraph;
struct AssetDiagnostic;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphPatchProvider;

// 문서가 쓰는 에셋 id다(목록마다 id 순, 중복 없음, 0 제외).
struct ROCKS_SOUNDGRAPHTOOLS_API SoundGraphReferenceIds {
    explicit SoundGraphReferenceIds(Allocator& allocator) noexcept
        : clips(allocator), waveTableBanks(allocator), modulators(allocator),
          modulationParameters(allocator), signalBuses(allocator) {
    }

    Array<Guid> clips;
    Array<Guid> waveTableBanks;
    Array<Guid> modulators;
    Array<Guid> modulationParameters;
    Array<Guid> signalBuses;

    // other의 id가 모두 여기에 있는지다(목록마다 따로 본다).
    bool Contains(const SoundGraphReferenceIds& other) const noexcept;
};

// 문서와 patches가 주는 Patch 문서(중첩 포함)의 id를 out에 채운다(먼저 비운다 —
// CollectSoundGraph*Ids 넷을 함께 부른다). 오류: Record 손상, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphReferenceIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                              SoundGraphReferenceIds& out,
                              const SoundGraphPatchProvider* patches = nullptr) noexcept;

// graph의 배열 다섯이 가리키는 에셋 id를 배열 순서대로 out에 채운다(먼저 비운다). 컴파일이 쓰는
// 테이블과 같다. 오류: 객체를 찾지 못함·대표 에셋이 아님(id 0) InvalidArgument, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void> SoundGraphTableIds(const SoundGraph& graph,
                                                          ObjectRegistry& registry,
                                                          const ObjectAccessContext& access,
                                                          SoundGraphReferenceIds& out) noexcept;

#if ROCKS_WITH_EDITOR_DATA

// 배열 다섯의 내용이다. handle만 쥐므로 가리키는 객체의 수명을 늘리지 않는다(그 패키지를 닫기 전에
// 쓴다).
struct SoundGraphReferenceTables {
    explicit SoundGraphReferenceTables(Allocator& allocator) noexcept
        : clips(allocator), waveTableBanks(allocator), modulators(allocator),
          modulationParameters(allocator), signalBuses(allocator) {
    }

    Array<ObjectHandle> clips;
    Array<ObjectHandle> waveTableBanks;
    Array<ObjectHandle> modulators;
    Array<ObjectHandle> modulationParameters;
    Array<ObjectHandle> signalBuses;
};

// graph의 배열 다섯을 out에 그대로 옮긴다(먼저 비운다, null 원소도 그대로). 오류: graph가
// SoundGraph가 아니면 TypeMismatch, 그 밖의 Registry 조회 오류, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
ReadSoundGraphReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle graph, SoundGraphReferenceTables& out) noexcept;

// graph의 배열 다섯을 tables로 바꾼다. 같은 배열은 손대지 않는다. 하나라도 바뀌었으면 changed를
// 켜고 올린 프로그램 byte를 비운다(프로그램은 배열 순서의 번호로 에셋을 가리킨다). changed는 먼저
// 끈다. 오류: graph 조회 오류, Registry 참조 변경 오류(앞 배열은 바뀌었을 수 있다 — 그때도
// changed가 켜지고 프로그램이 비었다).
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
WriteSoundGraphReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle graph, const SoundGraphReferenceTables& tables,
                          bool& changed) noexcept;

// 맞춤이 쓰는 것이다.
struct SoundGraphReferenceContext {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access;
    // 참조 에셋과 Patch의 패키지를 연다. 연 패키지는 부르는 쪽이 닫는다.
    CookDependencyOpener* opener = nullptr;
    // Patch 이름(진단)을 찾는 색인이다. 없어도 된다.
    const AssetIndex* index = nullptr;
    // 실패를 받는다. 없어도 된다.
    AssetDiagnostic* failure = nullptr;
};

// graph의 배열을 지금 문서와 그것이 부르는 Patch(중첩 포함)에 맞춘다. changed는
// WriteSoundGraphReferences와 같다. 없는 에셋(NotFound)과 형식이 다른 에셋은 배열에서 뺀다 — 그
// 노드는 컴파일이 진단한다(UnresolvedClip 등). 오류: registry·opener가 null이면 InvalidArgument,
// 그 밖의 패키지 열기 오류(손상·IO), Record 손상, Registry 오류, 할당 실패. 열기까지의 오류에서는
// 배열이 그대로다.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
SyncSoundGraphReferences(const SoundGraphReferenceContext& context, ObjectHandle graph,
                         bool& changed) noexcept;

// graph의 배열이 문서와 patches의 참조를 모두 담는지다(남는 참조는 괜찮다). 빠졌으면 거짓이고 그
// 첫 에셋을 missing에 쓴다. index가 있으면 색인에 없거나 형식이 다른 에셋은 세지 않는다(다시
// 저장해도 배열에 들지 않는다 — 컴파일이 진단한다). 오류: graph 조회 오류, Record 손상, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<bool>
SoundGraphReferencesInSync(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle graph, const SoundGraphPatchProvider& patches,
                           const AssetIndex* index, AssetId& missing) noexcept;

// Patch를 저장하면 배열이 낡는 SoundGraph를 찾는다: patch를 부르는 그래프(다른 Patch를 거쳐 부르는
// 것 포함) 가운데, patch와 그 중첩 Patch가 쓰는 에셋을 저장된 배열이 다 담지 않은 것이다. 그
// 그래프는 다시 저장해야 쿠킹된다. 저장된 상태는 색인으로 보고 그래프 패키지는 열지 않는다. 중첩
// Patch 패키지는 opener로 연다. patch는 지금 메모리의 문서를 쓴다. out은 먼저 비우고, 색인의 경로
// 순과 상관없는 찾은 순서다.
//
// 사용 예(Patch의 저장 전 hook):
//   Array<AssetId> stale(allocator);
//   (void)FindSoundGraphsMissingPatchReferences(context, patchObject, patchId, stale);
//
// 오류: registry·opener·index가 null이면 InvalidArgument, patch 조회 오류, Record 손상, 중첩 Patch
// 열기 오류(NotFound는 건너뛴다), 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
FindSoundGraphsMissingPatchReferences(const SoundGraphReferenceContext& context, ObjectHandle patch,
                                      AssetId patchId, Array<AssetId>& out) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::soundgraph
