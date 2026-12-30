#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 제품 에셋 타입 hook 묶음을 table에 등록한다(Docs/Design/RocksStrata 22장 STD42,
// MeshAnimationAssets 13.1절 1 — 명령 실행 파일과 에디터 셸이 같은 hook으로 패키지를 열고 고치고
// 복제한다): 텍스처 hook(설정 정규화·원본 재구성), 애니메이션 hook(Build 의존), 메시 hook(정점 입력
// 태그·complex 충돌 Build 의존 — MeshAnimationAssets 5.6절), 색 커브 atlas hook(굽기·Build
// 의존·정규화 — CurveAssets 4.3절), 머티리얼 hook(빌드 의존·static 변형 색인 태그 —
// MaterialSystem 12.11절 MS7c), 레벨 hook(값 본문 대표 에셋 표지·본문 태그 —
// LevelPackage 2.4·4.1절), 프리팹 hook(대표 표지·본문 태그·복제 — Prefab 11.4절). 등록 토큰은
// tokens에 붙는다(table보다 먼저 놓는다). state는 쓰지 않는다(AssetTypeHookSetup 칸 모양). 오류:
// 처음 실패한 등록의 오류(앞서 붙인 토큰은 tokens에 남는다).
//
// 사용 예:
//   AssetTypeHookTable hooks(allocator, types);
//   Array<AssetTypeHookRegistration> tokens(allocator);
//   if (auto registered = RegisterProductTypeHooks(nullptr, hooks, tokens); !registered) { ... }
ROCKS_PRODUCTASSETHOOKS_API Result<void>
RegisterProductTypeHooks(void* state, AssetTypeHookTable& table,
                         Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
