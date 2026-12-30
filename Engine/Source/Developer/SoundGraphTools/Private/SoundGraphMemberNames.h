#pragma once

#include "SoundPropertiesSchema.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphMembers.h>

// 이름이 있는 노드(입력·값 출력·변수)를 찾는 내부
// 도구다(Docs/Design/AudioSystem 3.60a.6–3.60a.7절). 새 노드 이름, 제목, 멤버 목록과 편집이 같은
// 규칙을 쓴다.
namespace rocks::soundgraph {

// 입력·값 출력·변수 속성의 이름 필드다.
inline constexpr StringView SoundMemberNameField = "name";

// 이름이 서로 겹치지 않아야 하는 묶음이다.
enum class SoundNameScope : uint8 {
    None,
    // 입력과 값 출력이다. Patch의 핀 키라 한 이름 공간이다(PatchPinNameClash).
    Interface,
    Variable
};

SoundNameScope SoundNameScopeOf(SoundDocumentRole role) noexcept;

// 이름이 있는 역할(입력·값 출력·변수 셋)의 멤버 종류다.
SoundGraphMemberKind SoundMemberKindOf(SoundDocumentRole role) noexcept;

// kind의 새 멤버가 쓰는 역할이다(변수는 읽기 노드다).
SoundDocumentRole SoundMemberRoleOf(SoundGraphMemberKind kind) noexcept;

// 새 멤버의 바탕 이름이다(Input·Output·Variable).
StringView SoundMemberBaseName(SoundDocumentRole role) noexcept;

// 노드의 이름이다(속성 byte를 빌린다). 이름이 없는 종류이거나 읽을 수 없으면 오류다.
Result<StringView> ReadSoundMemberName(const nodegraph::GraphNode& node,
                                       const SoundDocumentNodeType& type,
                                       Allocator& allocator) noexcept;

// 두 노드가 한 멤버인지다. 입력은 종류·버전·상태·속성 byte가 같아야 하고(컴파일러가 합치는
// 규칙이다), 변수는 값 타입과 속성 byte가 같아야 한다. 값 출력은 노드마다 따로다. 이름이 비었는지는
// 보지 않는다.
bool IsSameSoundMember(const nodegraph::GraphNode& left, const SoundDocumentNodeType& leftType,
                       const nodegraph::GraphNode& right,
                       const SoundDocumentNodeType& rightType) noexcept;

// scope에서 쓰는 이름을 문서의 모든 그래프에서 모은다(빈 이름은 뺀다). 읽을 수 없는 노드가 있으면
// 그 오류다 — 겹침을 모르는 채 이름을 정하지 않는다.
Result<void> CollectSoundMemberNames(const nodegraph::GraphDocument& document,
                                     const SoundGraphCatalog& catalog, SoundNameScope scope,
                                     Allocator& allocator, Array<String>& out) noexcept;

// name의 사본을 out 끝에 더한다.
Result<void> AddSoundName(Allocator& allocator, StringView name, Array<String>& out) noexcept;

// role과 값 타입의 문서 노드 종류다. Patch에서만 쓰는 종류는 patch일 때만 찾는다(없으면 null).
const SoundDocumentNodeType* FindSoundRoleType(SoundDocumentRole role, SoundPinType value,
                                               bool patch) noexcept;

// text가 Patch의 채널 핀 이름(In 0…, Out 0…)인지다(대소문자 무시).
bool IsSoundChannelPinName(StringView text) noexcept;

// 새 멤버가 쓸 수 없는 이름을 모은다: CollectSoundMemberNames의 이름과, patch이고 Interface면 채널
// 핀 이름이다. 오류는 CollectSoundMemberNames와 같다.
Result<void> CollectUnavailableSoundNames(const nodegraph::GraphDocument& document,
                                          const SoundGraphCatalog& catalog, SoundNameScope scope,
                                          bool patch, Allocator& allocator,
                                          Array<String>& out) noexcept;

} // namespace rocks::soundgraph
