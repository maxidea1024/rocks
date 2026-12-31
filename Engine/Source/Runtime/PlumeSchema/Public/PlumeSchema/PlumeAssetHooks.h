#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

// Plume 에셋 타입 hook이다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2, PUD181 — AssetSystem 16.2절 DependencyDeclarer). 그래프의 `Plume.Call` 노드가
// 부르는 스크립트(모듈·함수·동적 입력)를 Build 의존으로 보고한다 — SoundGraph Patch·머티리얼 함수
// 호출과 같다. Build 의존은 전이로 닫히므로 모듈이 부르는 함수가 바뀌어도 시스템이 다시 쿠킹된다.
// 쿠킹 해석기(PlumeCook)가 그 패키지를 의존으로 연다.
//
// 사용 예(에셋 서비스 초기화 — 등록 handle을 서비스 수명 동안 쥔다):
//   Array<AssetTypeHookRegistration> registrations(allocator);
//   if (auto registered = RegisterPlumeAssetHooks(table, registrations); !registered) { ... }
//
// 스레드: 등록은 표 소유 스레드에서 한다. CollectPlumeCallScripts는 문서를 읽기만 한다.
namespace rocks {

// document가 부르는 스크립트 에셋 id(PlumeCallNodeProperties.script — 포트 함수의 빈 id 제외)를
// out 끝에 더한다(비우지 않는다 — 여러 그래프를 모은 뒤 SortUniquePlumeCallScripts로 정리한다).
// 노드 종류 이름이 아니라 속성 Record schema로 Call 노드를 알아본다(다른 schema의 Record는
// 넘긴다). 오류: Record 손상(그 Record의 오류), 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void> CollectPlumeCallScripts(const nodegraph::GraphDocument& document,
                                                           Allocator& allocator,
                                                           Array<Guid>& out) noexcept;

// ids를 id 순으로 정렬하고 중복을 지운다.
ROCKS_PLUMESCHEMA_API void SortUniquePlumeCallScripts(Array<Guid>& ids) noexcept;

// table에 PlumeSystem·PlumeEmitter·PlumeScript의 Build 의존 hook을 등록하고 handle을 out 끝에
// 더한다(EditorOnly 그래프가 없는 조합에서는 아무것도 등록하지 않는다). 보고 범위: 시스템 그래프와
// 시스템 inlineScripts의 버전 그래프, 이미터 버전마다 그래프와 그 inlineScripts의 버전 그래프,
// 스크립트 버전 그래프 전부. 이미터·시스템은 cutout 텍스처 패키지도 보고한다(10-Renderers/
// 10.13-Pu6bCutoutBake.ko.md 10.13.5절 — 이미터 모든 버전과 시스템 slot 이미터 사본의 Sprite 렌더러
// cutoutTexture, 빈 참조·자기 패키지·패키지 밖 제외). 자기 참조는 보고하지 않는다(컴파일이 재귀
// 호출을 진단한다).
// PlumeSystem에는 태그 hook도 등록한다: 쿠킹 범위(CollectPlumeSystemRenderers)에 켜진 Sprite
// 렌더러가 있으면 머티리얼 사용 대상 유도 태그 `VertexInputType=PlumeSprite`를 낸다(Docs/Design/
// Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3절 PU6d1).
// 오류: 표의 등록 오류(이미 등록 AlreadyExists 등)·할당 실패. 실패하면 이번에 더한 handle은 놓는다.
ROCKS_PLUMESCHEMA_API Result<void>
RegisterPlumeAssetHooks(AssetTypeHookTable& table, Array<AssetTypeHookRegistration>& out) noexcept;

} // namespace rocks
