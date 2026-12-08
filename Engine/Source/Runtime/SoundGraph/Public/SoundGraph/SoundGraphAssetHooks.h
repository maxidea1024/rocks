#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

// SoundGraph 에셋 타입 hook이다(Docs/Design/AudioSystem 3.57.46절, AssetSystem 16.2절
// DependencyDeclarer). SoundGraph·SoundGraphPatch 문서의 `Sound.Patch` 노드가 부르는 Patch를 Build
// 의존으로 보고한다 — 머티리얼 함수 호출과 같다(MaterialSystem 4.4절). Build 의존은 전이로
// 닫히므로 중첩 Patch가 바뀌어도 바깥 그래프가 다시 쿠킹된다.
//
// 사용 예(에셋 서비스 초기화 — 등록 handle을 서비스 수명 동안 쥔다):
//   Array<AssetTypeHookRegistration> registrations(allocator);
//   if (auto registered = RegisterSoundGraphAssetHooks(table, registrations); !registered) { ... }
//
// 스레드: 등록은 표 소유 스레드에서 한다. CollectSoundGraphPatchIds는 문서를 읽기만 한다.
namespace rocks {

// document가 부르는 Patch 에셋 id 집합(SoundPatchProperties.patch — id 순, 중복 없음, 0 제외)을
// out에 채운다(먼저 비운다). 노드 종류 이름이 아니라 속성 Record schema로 Patch 노드를
// 알아본다(다른 schema의 Record는 넘긴다). 오류: Record 손상(그 Record의 오류), 할당 실패.
ROCKS_SOUNDGRAPH_API Result<void>
CollectSoundGraphPatchIds(const nodegraph::GraphDocument& document, Allocator& allocator,
                          Array<Guid>& out) noexcept;

// table에 SoundGraph·SoundGraphPatch의 Build 의존 hook을 등록하고 handle을 out 끝에 더한다
// (EditorOnly 문서가 없는 조합에서는 아무것도 등록하지 않는다). 자기 참조는 보고하지
// 않는다(컴파일이 RecursivePatch로 진단한다). 오류: 표의 등록 오류(이미 등록 AlreadyExists 등)·할당
// 실패. 실패하면 이번에 더한 handle은 놓는다.
ROCKS_SOUNDGRAPH_API Result<void>
RegisterSoundGraphAssetHooks(AssetTypeHookTable& table,
                             Array<AssetTypeHookRegistration>& out) noexcept;

} // namespace rocks
