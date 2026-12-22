#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/ContentSignature.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 쿠킹 루트의 매니페스트를 여는 정책이다(Docs/Design/ContentSigning.ko.md 7절 4). EngineAssets와
// 호스트의 문구 읽기(EngineAssets HostCookedTexts)가 함께 써서 정책이 한 벌이다.
namespace rocks {

// OpenCookedManifest가 어떻게 열었는지다. 실패해도 채운 칸은 유효하다.
struct CookedManifestOpenInfo {
    // 서명 봉투를 검증했는지와 그 contentVersion이다.
    bool contentSigned = false;
    uint64 contentVersion = 0;
    // 봉투가 없어 서명하지 않은 CookedManifest.rman을 읽기로 했는지다(개발 빌드만). rman을
    // 읽지 못한 실패여도 참이다. EngineAssets가 경고를 남긴다(HostCookedTexts는 같은 쿠킹을 먼저
    // 여는 것이라 되풀이하지 않는다).
    bool readsUnsigned = false;
    // 봉투·매니페스트 판정의 진단이다.
    AssetDiagnostic diagnostic{};
};

// cookedRoot(끝 구분자 없는 쿠킹 루트)의 매니페스트를 연다.
//   - `CookedManifest.rsig`가 있으면 그것만 한 번 읽어 trust로 검증하고, 같은 버퍼 안의 매니페스트
//     byte를 읽는다(rman은 보지 않는다). 봉투 자리가 일반 파일이 아니면 없는 것과 같다.
//   - 없으면 출시 빌드(IsReleaseBuild)는 실패하고, 그 밖은 `CookedManifest.rman`을 읽는다.
//
// trust는 실행 파일의 신뢰 정보다(EngineAssetsSubsystem::SetContentTrust로 등록한 것 — 없으면
// null). 실패하면 걸린 단계 이름을 stage에 쓴다: "manifest path", "content trust",
// "content signature (<칸>)", "content signature read", "content signature", "manifest read",
// "manifest parse". 로그는 남기지 않는다.
//
// 오류: 봉투가 있는데 trust가 null InvalidArgument, 봉투 검증 오류(VerifyContentEnvelope), 출시
// 빌드에 봉투가 없음·rman이 없음 NotFound, 크기 상한 초과 CapacityExceeded, 파일 오류,
// ReadCookedManifest의 오류, 할당 실패.
//
// 사용 예:
//   StringBuilder<64> stage(allocator);
//   CookedManifestOpenInfo info;
//   auto manifest = OpenCookedManifest(allocator, files, cookedRoot, trust, stage, info);
//   if (!manifest) { Log::Error(..., stage.View(), ErrorCodeName(manifest.Error())); }
ROCKS_ASSETRUNTIME_API Result<CookedManifest>
OpenCookedManifest(Allocator& allocator, platform::FileSystem& files, StringView cookedRoot,
                   const ContentTrust* trust, StringBuilderBase& stage,
                   CookedManifestOpenInfo& info) noexcept;

} // namespace rocks
