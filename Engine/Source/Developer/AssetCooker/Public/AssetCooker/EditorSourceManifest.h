#pragma once

#include <AssetCooker/CookConfig.h>
#include <AssetRuntime/CookedManifest.h>

// 에디터 원천 매니페스트 머리다(Docs/Design/AssetSystem 22.4절 1 — SP-AS5).
namespace rocks {

// 에디터 원천 모드 AssetManager가 쓸 빈 매니페스트(항목 없음·artifact 없음)를 out에 만든다. 머리
// 칸은 같은 프로필·설정으로 쿠킹할 때의 값과 같다: profileId, profileSettings(HashTargetProfile),
// cookSettings·engineContentSettings 해시, shaderSettings, cookerVersion(CookerVersion), cookedBy
// (지금 엔진 버전), backend 표(MakeCookedManifestBackends). 로더가 패키지 Summary의 프로필·쿠커
// 버전을 이 머리와 대조하므로 profile·settings는 원천이 쿠킹에 쓰는 원천 프로필·설정이어야 한다
// (22.4절 5 "원천 설정" — 호스트 프로필이 아니다). 항목은 AssetManager::AddEntries가 넣는다.
//
// 예:
//   CookedManifest manifest(allocator);
//   if (auto made = MakeEditorSourceManifest(context, sourceProfile, sourceSettings, content,
//                                            manifest); !made) { ... }
//
// 오류: 타입 미등록 NotFound(해시), 할당 실패는 그 오류다. 실패하면 out은 빈 매니페스트다.
ROCKS_ASSETCOOKER_API Result<void>
MakeEditorSourceManifest(const CookConfigContext& context, const TargetProfile& profile,
                         const CookSettings& settings, const EngineContentSettings& engineContent,
                         CookedManifest& out) noexcept;

} // namespace rocks
