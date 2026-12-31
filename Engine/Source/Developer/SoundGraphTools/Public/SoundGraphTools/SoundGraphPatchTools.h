#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>

// SoundGraph Patch 도구다(Docs/Design/AudioSystem 3.57.46절 — UE UMetaSoundPatch 대응).
//
// - interface: CollectSoundGraphPatchInterface가 Patch 문서의 입력·출력 핀 목록을 만든다(컴파일·
//   사본 갱신·검사가 같이 쓴다).
// - 공급: 컴파일러는 SoundGraphPatchProvider로 `Sound.Patch` 노드가 부르는 Patch 문서를 찾는다.
//   SoundGraphPatchSources는 문서 사본을 쥐는 공급자다(쿠킹 처리기·에디터가 Gather로 모으고, 시험은
//   Add로 더한다).
//
// 사용 예(쿠킹 처리기 — 의존 패키지를 열어 중첩 Patch까지 모은다):
//   Array<Guid> roots(allocator);
//   (void)CollectSoundGraphPatchIds(graph.document, allocator, roots);
//   SoundGraphPatchSources patches(allocator);
//   (void)patches.Gather(roots.View(), registry, access, context.dependencies, context.index,
//                        context.failure);
//   // SoundGraphCompileInput.patches = &patches
//
// 스레드: 에셋 객체 Registry의 소유 스레드다(Gather). 다 모은 뒤 Find는 읽기만이다.
namespace rocks {

class AssetIndex;
class CookDependencyOpener;
class ObjectRegistry;
struct AssetDiagnostic;

} // namespace rocks

namespace rocks::soundgraph {

// Patch 중첩 깊이 상한이다(3.57.46절 — 넘으면 PatchTooDeep).
inline constexpr uint32 MaxSoundPatchDepth = 32;
// 펼친 그래프의 노드 수 상한이다(nodegraph::MaxGraphNodes와 같은 차수 — 넘으면 PatchTooLarge).
// 프로그램 노드 수 상한(MaxSoundGraphNodes)은 빌더가 따로 센다.
inline constexpr uint32 MaxExpandedSoundGraphNodes = 65536;

// Patch interface 핀 하나다.
struct SoundPatchInterfacePin {
    // 핀 키(이름 — 호출 노드의 핀 키와 같다)다.
    Name key;
    SoundPinType type = SoundPinType::Float;
    bool output = false;
    // interface 노드와 그 위 핀이다(입력 노드 Value·입력 형식 In i·출력 노드 Out i·값 출력 Value).
    Guid node{};
    Name pin;
    // 입력 형식·출력 노드 핀의 채널 번호다(이름 붙은 핀은 0).
    uint32 channel = 0;
    // 이름 붙은 핀(입력 노드·값 출력 노드)이다. 거짓이면 채널 핀이다.
    bool named = false;
    // 표시 이름이다(노드 속성 byte 안 이름이나 정적 핀 이름 — 문서보다 오래 쓰지 않는다).
    StringView name;
    // 이름 붙은 입력 노드의 속성 Record다(기본값이 들어 있다 — name처럼 문서보다 오래 쓰지 않는다).
    Span<const uint8> properties;
};

// interface를 만들며 찾은 문서 문제 하나다(코드와 노드).
struct SoundPatchInterfaceProblem {
    SoundGraphDiagnosticCode code = SoundGraphDiagnosticCode::InvalidProperties;
    Guid node{};
};

// Patch 문서의 interface를 pins에 채운다(둘 다 먼저 비운다): 입력 = 입력 형식 노드의 In i(채널 순)
// + `Sound.Input.*`(이름 순 — NodeGraph 이름 순서), 출력 = 출력 노드의 Out i(채널 순) +
// `Sound.ValueOutput.*`(이름 순). 이름은 names에 intern한다(컴파일 입력과 같은 pool). 문제는
// problems에 남기고 그 핀은 뺀다: 속성을 읽을 수 없음 InvalidProperties, 빈 입력·출력 이름
// EmptyInputName·EmptyOutputName, 입력 형식 노드 둘 이상 DuplicateInputFormat(모든 입력 형식 노드.
// 핀은 id가 가장 작은 노드의 것만 쓴다), 입력·출력 전체에서 겹친 이름 PatchPinNameClash(그 이름을
// 쓴 모든 노드. 핀은 앞의 것만 쓴다), 이름 붙은 핀이 쓴 그 쪽 채널 핀 이름(입력 `In i`·출력 `Out
// i`) PatchPinNameClash(그 이름을 쓴 노드), 하위 그래프를 평탄화할 수 없음 Collapsed*(접힌 노드 —
// 핀 없음). 컴파일과 같은 그래프 — 하위 그래프를 평탄화한 주 그래프를 본다. 오류: 주 그래프 없음
// InvalidArgument, Record 손상 밖의 읽기 오류, intern·할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphPatchInterface(const nodegraph::GraphDocument& document,
                                const SoundGraphCatalog& catalog, NamePool& names,
                                Allocator& allocator, Array<SoundPatchInterfacePin>& pins,
                                Array<SoundPatchInterfaceProblem>& problems) noexcept;

// 공급자가 돌려주는 Patch 하나다. 문서는 공급자 수명 동안 살아 있다.
struct SoundGraphPatchSource {
    Guid asset{};
    // 진단 접두 "(Patch <name>) "의 이름이다(에셋 경로 등).
    StringView name;
    const nodegraph::GraphDocument* document = nullptr;
};

// 컴파일러가 Patch 문서를 찾는 곳이다. 문서의 Name은 컴파일 입력 names와 같은 pool이어야 한다.
class SoundGraphPatchProvider {
public:
    // asset Patch다. 없으면 null이다(컴파일 오류 MissingPatch).
    virtual const SoundGraphPatchSource* Find(Guid asset) const noexcept = 0;

protected:
    ~SoundGraphPatchProvider() = default;
};

// 문서 사본을 쥐는 공급자다.
class ROCKS_SOUNDGRAPHTOOLS_API SoundGraphPatchSources final : public SoundGraphPatchProvider {
public:
    // allocator는 사본·목록이 쓴다. 공급자보다 오래 산다.
    explicit SoundGraphPatchSources(Allocator& allocator) noexcept;

    SoundGraphPatchSources(const SoundGraphPatchSources&) = delete;
    SoundGraphPatchSources& operator=(const SoundGraphPatchSources&) = delete;

    // document 사본을 asset으로 더한다. 오류: null asset InvalidArgument, 이미 있음 AlreadyExists,
    // 할당 실패.
    Result<void> Add(Guid asset, StringView name,
                     const nodegraph::GraphDocument& document) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // roots에서 시작해 opener로 Patch 패키지를 열고 그 문서가 부르는 Patch까지(중첩, 같은 에셋은 한
    // 번) 사본을 더한다. 이름은 index의 논리 경로다(index가 null이거나 없으면 id 표기). opener가
    // null이면 아무것도 열지 않는다. 열리지 않는 id(NotFound)와 SoundGraphPatch가 아닌 에셋은
    // 건너뛴다(컴파일이 MissingPatch로 진단한다). 오류: opener의 그 밖 오류, Registry 오류, 할당
    // 실패 — 실패마다 failure를 채운다(opener 진단, 그 밖은 오류만).
    Result<void> Gather(Span<const Guid> roots, ObjectRegistry& registry,
                        const ObjectAccessContext& access, CookDependencyOpener* opener,
                        const AssetIndex* index, AssetDiagnostic* failure) noexcept;
#endif

    const SoundGraphPatchSource* Find(Guid asset) const noexcept override;

    usize Size() const noexcept {
        return entries_.Size();
    }

    // index번째로 더한 Patch의 에셋 id다(index < Size()).
    Guid AssetAt(usize index) const noexcept {
        return entries_[index]->source.asset;
    }

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator), document(allocator) {
        }

        String name;
        nodegraph::GraphDocument document;
        SoundGraphPatchSource source;
    };

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::soundgraph
