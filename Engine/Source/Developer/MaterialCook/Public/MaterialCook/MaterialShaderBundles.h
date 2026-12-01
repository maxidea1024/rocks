#pragma once

#include <Core/Containers/Array.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MaterialCook/MaterialShaderJobCounts.h>
#include <MaterialCook/MaterialShaderSetRebuilder.h>
#include <ShaderCompiler/MaterialShaderBundleSource.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 머티리얼 셰이더 묶음 원천이다(Docs/Design/MaterialSystem 12.8절 MS3d4, ShaderSystem 16.5절
// SSD87). MaterialCook 모듈 수명 객체가 Startup에서 MaterialShaderBundleSources()에 등록한다.
// 명령마다 쓰는 것(실행 안 표·다시 만들기 hook)은 MaterialCookRunBinding이 건다.
//
// Collect: 이번 게시가 담을 패키지 중 Material마다 (AssetId, cookKey)로 Record를 실행 안 표 →
// 너겟(request.nuggets) → 다시 만들기 hook 순으로 찾고, 프로필 형식마다 그 형식의 (형식, 품질)
// 항목을 묶음으로 sink.Add한다. Record가 없거나(다시 쿠킹하라는 영어 Log) 프로필 형식 항목이
// 없으면 sink.Report(MaterialShaderSetMissing)다 — 조용히 빼지 않는다. verify면 hook으로 다시 만든
// Record와 집합 id를 대조한다. traits engineDefaultMaterial인 묶음은 정점 입력을 등록부 전부로
// 넘기고 형식마다 완결(머티리얼 셰이더 타입 전부 × 정점 입력 전부)을 검사해, 빠지면 그 형식 묶음
// 대신 MaterialDefaultIncomplete를 Report한다(11.3절 EC3).
//
// job 수(12.8절 MS3e): (형식, 셰이더 집합)마다 라이브러리 단계와 같은 열거로 조합을 세어
// 머티리얼마다 영어 Log Info 한 줄(축별 수·job 수)과 끝에 합계 한 줄을 남긴다. 형식 사실이 없으면
// 셀 수 없어 그 형식은 MaterialShaderSetMissing이다. 프로필 materialShaderJobError를 넘으면
// MaterialShaderJobsOverLimit 오류이고 그 머티리얼의 묶음은 넘기지 않는다(컴파일하지 않는다),
// materialShaderJobWarning을 넘으면 같은 코드의 경고다(0이면 끔).
//
// 스레드: 쿠킹 실행기 스레드(단계 Run) 전용이다.
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialShaderBundles final
    : public shader::MaterialShaderBundleSource {
public:
    MaterialShaderBundles() noexcept = default;

    MaterialShaderBundles(const MaterialShaderBundles&) = delete;
    MaterialShaderBundles& operator=(const MaterialShaderBundles&) = delete;

    // 명령의 실행 안 표·다시 만들기 hook·형식 사실(job 수 열거와 엔진 기본 머티리얼 완결 검사 —
    // 처리기와 같은 LoadMaterialCookFormats 표, 빌린다, 필수)·job 수 배열(빌림 — Collect가 비우고
    // 머티리얼마다 한 줄을 package 순으로 담는다, null이면 담지 않는다)을 건다(표·hook은 null일
    // 수 있다 — 너겟만 본다). 오류: 이미 걸려 있음 Busy, 형식 사실이 빔 InvalidArgument.
    Result<void> Bind(MaterialShaderBundleTable* table, MaterialShaderSetRebuilder* rebuilder,
                      Span<const shader::ShaderFormatFacts> formats,
                      Array<MaterialShaderJobCounts>* jobs = nullptr) noexcept;
    void Unbind() noexcept;

    Result<void> Collect(const CookArtifactRequest& request,
                         const shader::ShaderTypeRegistry& shaderTypes,
                         shader::MaterialShaderBundleSink& sink) noexcept override;

    // 마지막 Collect에서 다시 만든 Record 수다(캐시가 꺼졌거나 밀린 반복 쿠킹의 비용 — 보고용).
    uint64 Rebuilt() const noexcept {
        return rebuilt_;
    }

private:
    MaterialShaderBundleTable* table_ = nullptr;
    MaterialShaderSetRebuilder* rebuilder_ = nullptr;
    Span<const shader::ShaderFormatFacts> formats_{};
    Array<MaterialShaderJobCounts>* jobs_ = nullptr;
    bool bound_ = false;
    uint64 rebuilt_ = 0;
};

// MaterialCook 모듈의 원천 하나다(모듈 수명 객체가 등록하고 호스트가 Bind한다).
ROCKS_MATERIALCOOK_API MaterialShaderBundles& MaterialCookShaderBundles() noexcept;

} // namespace rocks
