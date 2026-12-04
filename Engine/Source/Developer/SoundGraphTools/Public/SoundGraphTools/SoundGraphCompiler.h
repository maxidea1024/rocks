#pragma once

#include <AudioAssets/SoundPcm.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>

// SoundGraph 문서 컴파일러다(Docs/Design/AudioSystem 3.57.4·3.57.17절). GraphDocument(도메인
// `Sound`)를 불변 SoundGraphProgram으로 옮긴다.
//
// 순서: 도메인 확인 → 문서 불변식 검사 → 하위 그래프 평탄화 → 종류 해석 → 가지치기(UE
// PruneNodesWithoutExternalDependency — 그래프 입력에서 닿거나 출력으로 닿는 노드와 그 출처만
// 남긴다) → 노드 id 순으로 빌더에 넣기(Reroute를 지나 출처를 찾고, 타입이 다르면 자동 변환 노드) →
// Build(위상 정렬·칸 배정).
//
// 사용 예:
//   GraphDiagnosticList diagnostics(allocator);
//   const SoundGraphCompileInput input{document, registry, catalog, names, &clips, assetId};
//   auto program = CompileSoundGraph(input, allocator, diagnostics);
//   if (!program && program.Error() == ErrorCode::InvalidArgument) {
//       // diagnostics.items에 위치·코드가 있다
//   }
namespace rocks::soundgraph {

// 문서의 Clip 값(SoundClip 에셋 id)을 PCM 스냅숏으로 바꾼다. 쿠킹은 의존 에셋에서, 에디터는 로드된
// 에셋에서 준다.
class SoundGraphClipResolver {
public:
    virtual ~SoundGraphClipResolver() noexcept = default;

    // asset(0 아님)의 PCM이다. 실패는 진단 UnresolvedClip이 된다(null도 실패로 본다).
    virtual Result<SharedPtr<const SoundPcm>> ResolveClip(Guid asset) noexcept = 0;
};

// 컴파일 입력이다. 모두 컴파일 동안 살아 있어야 한다.
struct SoundGraphCompileInput {
    const nodegraph::GraphDocument& document;
    // 문서 검사·Reroute 판정에 쓴다(catalog가 등록되어 있어야 한다).
    const nodegraph::NodeTypeRegistry& registry;
    const SoundGraphCatalog& catalog;
    // 문서 Name의 pool이다(registry와 같은 pool).
    NamePool& names;
    // Clip 값이 있는 문서에 필요하다(nullptr이면 그 값은 UnresolvedClip).
    SoundGraphClipResolver* clips = nullptr;
    // 진단의 자산 id다.
    Guid asset;
};

// 문서를 프로그램으로 컴파일한다. 진단(Warning 포함)을 diagnostics 끝에 더한다. 오류: 문서
// 오류(Error 진단이 하나 이상 — 위치·코드는 diagnostics) InvalidArgument, catalog가 등록되지 않음
// NotFound, 이름 조회 오류, 할당 실패. 같은 문서·같은 clip이면 같은 프로그램이다(결정적). 스레드:
// 어느 스레드든 된다(문서·registry·catalog를 읽기만 한다 — 등록 변경과 같이 돌리지 않는다).
ROCKS_SOUNDGRAPHTOOLS_API Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraph(const SoundGraphCompileInput& input, Allocator& allocator,
                  nodegraph::GraphDiagnosticList& diagnostics) noexcept;

} // namespace rocks::soundgraph
