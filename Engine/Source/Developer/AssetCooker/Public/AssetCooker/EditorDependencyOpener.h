#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/EditorPackageSet.h>

// 에디터 패키지 집합 위 처리기 의존 열기다(Docs/Design/MaterialSystem 16절 MAS12 — 쿠킹 실행기와
// 머티리얼 셰이더 묶음 다시 만들기 hook이 함께 쓴다). 이미 열린 패키지는 그 handle을 주고, 새로 연
// 수를 opens에 센다. 닫기는 부른 쪽이 EditorPackageSet::CloseOpened로 한다.
//
// 사용 예:
//   uint64 opens = 0;
//   EditorDependencyOpener dependencies(packages, opens);
//   context.dependencies = &dependencies;
//
// 스레드: 집합의 소유 스레드 전용이다. 수명: packages·opens보다 오래 쓰지 않는다.
namespace rocks {

class EditorDependencyOpener final : public CookDependencyOpener {
public:
    EditorDependencyOpener(EditorPackageSet& packages, uint64& opens) noexcept
        : packages_(packages), opens_(opens) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        // 채우지 않은 파생 패키지는 Open이 채운다.
        const EditorPackageInfo* opened = packages_.Find(id);
        if (opened != nullptr && !opened->unfilled) {
            return Result<ObjectHandle>::Success(opened->package);
        }

        ++opens_;
        return packages_.Open(id, nullptr, failure);
    }

    Result<ObjectHandle> OpenForReference(AssetId id, AssetDiagnostic* failure) noexcept override {
        if (const EditorPackageInfo* opened = packages_.Find(id)) {
            return Result<ObjectHandle>::Success(opened->package);
        }

        ++opens_;
        return packages_.OpenForReference(id, nullptr, failure);
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        const EditorPackageInfo* opened = packages_.Find(id);
        return opened != nullptr ? opened->store : nullptr;
    }

private:
    EditorPackageSet& packages_;
    uint64& opens_;
};

} // namespace rocks
