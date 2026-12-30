#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageWriter.h>

// 저장 그래프의 Soft 참조 값이 World 데이터를 값으로 담는 대표 에셋(레벨 — AssetTypeHooks::
// valueGraphRepresentative) 안 객체 경로를 가리키면 거부하는 writer
// 검사다(Docs/Design/LevelPackage/ 04-CookDuplicateReferences.ko.md 4.3절 — 그 패키지의 export는
// 대표 에셋뿐이라 풀리지 않는다). 에디터 저장(EditorPackageSet)과 쿠킹 쓰기(AssetCooker)가 같이
// 쓴다.
//
// 판정: 대상은 색인 항목의 대표 타입과 hook 표지로 본다. 경로가 빈 값(에셋 자체)·null 대상은
// 정상, 색인에 없는 대상은 색인 검증(MissingDependency)이 보고하므로 통과, 이 프로세스에 hook이
// 없는 대표 타입(로드되지 않은 모듈)도 통과다. 거부는 code WorldObjectSoftReference·오류
// InvalidArgument다(writer가 related = 대상 에셋으로 실패한다).
//
// 사용 예:
//   WorldObjectSoftReferenceCheck check(index, hooks);
//   PackageWriteOptions options;
//   options.softReferenceCheck = &check;
//
// 수명·스레드: index·hooks는 빌림이다(검사보다 오래 산다). 색인 소유 스레드에서 쓴다(writer 호출
// 동안).
namespace rocks {

class ROCKS_ASSETDATABASE_API WorldObjectSoftReferenceCheck final
    : public PackageSoftReferenceCheck {
public:
    WorldObjectSoftReferenceCheck(const AssetIndex& index, const AssetTypeHookTable& hooks) noexcept
        : index_(index), hooks_(hooks) {
    }

    // 오류: 거부 InvalidArgument(code WorldObjectSoftReference), 색인·hook 조회의 그 밖 오류.
    Result<void> Check(const SoftReferenceInfo& info, AssetDiagnosticCode& code) noexcept override;

private:
    const AssetIndex& index_;
    const AssetTypeHookTable& hooks_;
};

} // namespace rocks
