#pragma once

#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialShaderSetRebuilder.h>

// 에디터 패키지로 셰이더 묶음 Record를 다시 만드는 hook 구현이다(Docs/Design/MaterialSystem 12.8절
// MS3d4b). 단계 요청의 에디터 패키지 집합(CookArtifactRequest::editorPackages)에서 머티리얼
// 패키지를 열고, 처리기의 BuildBundles를 너겟 없이 돌린다(늘 새로 번역 — verify의 기준값). 이번에
// 연 패키지는 끝에 닫는다.
//
// 사용 예(호스트 — 처리기 옆에 두고 실행 범위 연결에 넘긴다):
//   MaterialEditorShaderSetRebuilder rebuilder(processors.material);
//   MaterialCookRunBinding binding(MaterialCookShaderBundles(), &bundles, &rebuilder, formats);
//
// 스레드: 쿠킹 실행기 스레드(단계 Run) 전용이다. 수명: processor보다 오래 쓰지 않는다.
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialEditorShaderSetRebuilder final
    : public MaterialShaderSetRebuilder {
public:
    explicit MaterialEditorShaderSetRebuilder(const MaterialCookProcessor& processor) noexcept
        : processor_(&processor) {
    }

    // package의 Record를 out에 만든다. 만들 수 없으면(에디터 패키지 집합 없음·패키지 열기 실패·
    // 처리기 실패) 영어 Log Error와 false다. 오류: 할당 실패, 이번에 연 패키지 닫기 실패.
    Result<bool> Rebuild(const CookArtifactRequest& request, const CookedManifestEntry& package,
                         MaterialShaderBundleRecord& out) noexcept override;

    uint64 NodeRevision() const noexcept override {
        return processor_->NodeRevision();
    }

private:
    const MaterialCookProcessor* processor_;
};

} // namespace rocks
