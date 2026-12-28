#pragma once

#include <AssetCooker/CookArtifacts.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>

// 셰이더 묶음 Record 다시 만들기 hook이다(Docs/Design/MaterialSystem 12.8절 MS3d4 — 실행 안 표에도
// 너겟에도 Record가 없는 재사용 패키지, 또는 verify). 호스트가 에디터 패키지 집합과 의존 열기로
// 구현한다(에디터 패키지를 열어 모으고 그 대상들을 번역해 Record를 만든다).
//
// 스레드: 쿠킹 실행기 스레드(단계 Run) 전용이다.
namespace rocks {

class MaterialShaderSetRebuilder {
public:
    // package의 Record를 out에 만든다(out을 비우고 채운다). 만들 수 없으면(에디터 패키지 없음·번역
    // 실패) false다. 오류: 할당 실패.
    virtual Result<bool> Rebuild(const CookArtifactRequest& request,
                                 const CookedManifestEntry& package,
                                 MaterialShaderBundleRecord& out) noexcept = 0;

    // 지금 다시 만들면 쓸 머티리얼 노드의 번호다(지형 14.6.1절 — MaterialNodeSnapshot::Revision).
    // 키를 만든 때와 번호가 다르면 다시 만든 결과가 그 키의 것이 아니다.
    virtual uint64 NodeRevision() const noexcept = 0;

protected:
    ~MaterialShaderSetRebuilder() = default;
};

} // namespace rocks
