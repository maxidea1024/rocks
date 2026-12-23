#pragma once

#include "ShellWorldSettingsClass.h"

#include <EditorFramework/Shell/ShellAssetEvents.h>

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <ProductAssetImporters/ProductImporterSet.h>

namespace rocks::editor {

// 셸의 에셋 재료다(Docs/Design/RocksStrata 22.4절 2): 에셋 타입 세션(에셋 타입 모듈 시작 — 편집
// World가 생기면 엔진 TypeRegistry로 바꾼다), 제품 hook 표, 제품 임포터 표(23장 STD50), 에디터 에셋
// 세션, revision 변경 알림.
// RunWindows가 창 집합·패널 등록부보다 먼저 만든다(패널 내용이 세션을 쥔다 — 나중에 부서진다).
// UI 스레드 전용이다.
//
// 이름 pool은 sharedNames(호스트 설정 pool — Docs/Design/RocksStrata 40.12절 SN1a, 셸 pool 하나)다.
// 없으면(설정 문맥 없는 시험 호스트) 타입 세션이 자기 pool을 연다.
//
// 수명: modules·sharedNames는 이 객체보다 오래 산다. 소멸 순서가 세션 닫기 → 임포터 등록 해제 →
// 임포터 표 → 임포터 묶음 → hook 등록 해제 → hook 표 → 타입 세션이다(멤버 선언 역순).
class ShellAssets {
public:
    ShellAssets(Allocator& allocator, ModuleLoader& modules, NamePool* sharedNames) noexcept;
    ShellAssets(const ShellAssets&) = delete;
    ShellAssets& operator=(const ShellAssets&) = delete;

    // 타입 세션 시작 → 제품 hook 등록 → 제품 임포터 등록 → 플러그인 임포터 등록 → 프로젝트
    // WorldSettings 클래스 해석 (settings — null이면 WorldSettings, 41.3절 4) → 세션 열기다(빈
    // projectDirectory는 엔진 전용). 실패는 Error 로그와 그 오류다(호출자는 ProjectOpenFailed로
    // 끝낸다 — 임포터 없는 세션으로 조용히 열지 않는다). 플러그인 임포터 실패는 Error만 남기고
    // 연다(그 형식만 못 읽는다). 클래스 해석 실패는 열기 실패가 아니다(WorldSettingsClass가
    // 알린다).
    Result<void> Open(StringView projectDirectory,
                      const config::ConfigContext* settings = nullptr) noexcept;

    // 프로젝트 WorldSettings 클래스다(Open이 풀었다 — 레벨 세션 설정·실패 알림이 쓴다).
    ShellWorldSettingsClass& WorldSettingsClass() noexcept {
        return worldSettingsClass_;
    }

    // 프레임 맨 앞에서 세션 감시를 돌리고 revision이 바뀌었으면 알린다(창 집합 background update).
    void Tick() noexcept;

    EditorAssetSession& Session() noexcept {
        return session_;
    }

    ShellAssetEvents& Events() noexcept {
        return events_;
    }

    TypeRegistry& Types() noexcept {
        return types_.Types();
    }

    // 제품 hook 표다(에셋 세션 패키지 집합 설정의 표 — 이 객체와 같은 수명, 세션 열림과 무관).
    const AssetTypeHookTable& Hooks() const noexcept {
        return hooks_;
    }

    // 셸 기능이 hook·확장을 더하는 같은 표다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
    // c-D2 — Sparks 레벨 사본 binder). 등록 handle은 이 객체보다 먼저 놓는다.
    AssetTypeHookTable& Hooks() noexcept {
        return hooks_;
    }

    // 타입 세션의 이름 pool이다(에디터 에셋 원천 — 39.3절 4).
    NamePool& Names() noexcept {
        return types_.Names();
    }

private:
    // 플러그인 임포터 목록을 찾는 로더다.
    ModuleLoader* modules_;
    AssetTypeSession types_;
    AssetTypeHookTable hooks_;
    Array<AssetTypeHookRegistration> hookTokens_;
    ProductImporterSet productImporters_;
    AssetImporterTable importers_;
    Array<AssetImporterRegistration> importerTokens_;
    ShellWorldSettingsClass worldSettingsClass_;
    EditorAssetSession session_;
    ShellAssetEvents events_;
};

} // namespace rocks::editor
