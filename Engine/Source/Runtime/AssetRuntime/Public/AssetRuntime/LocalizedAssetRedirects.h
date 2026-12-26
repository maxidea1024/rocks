#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/CultureTag.h>

// 언어별 에셋 판의 실행 중 해석 표다(Docs/Design/Localization 6.5절 "LZ5d3 구현 규칙"). 쿠킹
// 매니페스트의 짝 테이블(원본, 언어, 판)과 요청 언어로 원본 AssetId → 판 AssetId 표 한 벌을 짓는다.
// AssetManager가 요청 들머리와 의존 로드에서 이 표로 AssetId를 바꾼다(UE
// FFilePackageStoreBackend::GetPackageRedirectInfo의 LocalizedPackages 자리).
//
// 사용 예:
//   LocalizedAssetRedirects redirects(allocator);
//   auto culture = CultureTag::Parse("ko-KR");
//   if (auto built = redirects.Build(manifest.localizedVariants.View(), culture.Value()); !built) {
//       // 표는 앞 내용 그대로다.
//   }
//   const AssetId loaded = redirects.Resolve(intro); // ko-KR·ko 판이 있으면 그 판, 없으면 intro
//
// 스레드: 한 스레드에서 쓴다(외부 동기화). Build·Clear를 Resolve·Entries와 동시에 부르지 않는다
// (AssetManager는 소유 스레드에서만 짓고 로더가 같은 스레드에서 읽는다 — LZ5d3b).
namespace rocks {

// 에셋 타입 하나가 따로 쓰는 언어다(Docs/Design/Localization 6.5절 "LZ11 구현 규칙" — 에셋 그룹의
// 언어. 화면은 한국어, 음성은 영어인 게임). 타입은 원본 에셋의 대표 타입과 정확히 같은 것만
// 맞는다(파생 타입은 아니다 — UE 에셋 그룹과 같다).
//
// 사용 예:
//   const AssetTypeCulture voices[] = {{TypeIdOf<SoundWave>(), english}};
struct AssetTypeCulture {
    TypeId type{};
    CultureTag culture;
};

// 원본 하나의 판이다.
struct LocalizedAssetRedirect {
    AssetId source{};
    AssetId variant{};
};

class ROCKS_ASSETRUNTIME_API LocalizedAssetRedirects final {
public:
    // allocator는 표보다 오래 살아야 한다.
    explicit LocalizedAssetRedirects(Allocator& allocator) noexcept;
    LocalizedAssetRedirects(const LocalizedAssetRedirects&) = delete;
    LocalizedAssetRedirects& operator=(const LocalizedAssetRedirects&) = delete;

    // 요청 언어의 표를 짓는다. pairs는 검증한 매니페스트의 짝 테이블이다((원본 GuidLess, 언어 byte)
    // 엄격 오름차순 — CookedManifest v9). 원본마다 그 행들의 언어를 폴더로 SelectCultureFolders를
    // 불러 사슬 순 첫 폴더의 판을 고르고, 맞는 폴더가 없으면 행을 넣지 않는다(원본을 쓴다 — 판
    // 언어에 원문 언어 en은 없으므로 en 요청은 en-US 같은 en 계열 지역 판만 고른다). requested가
    // pseudo 언어면 빈 표다(pseudo는 원본 에셋을 보인다).
    // pairs는 이 호출 동안만 빌린다. 성공하면 내용을 바꾸고, 실패하면 앞 내용 그대로다.
    //
    // 예: 짝 {Intro: ko, ko-KR}에 requested ko-KR → Intro는 ko-KR 판, requested ko도 ko-KR 판(ko의
    // 확장형 ko-Kore-KR이 사슬 첫 단계라 ko-KR 폴더가 ko 폴더보다 먼저 맞는다), 짝 {Intro: ko}에
    // requested ko-KR → ko 판, requested ja → 행 없음.
    //
    // 오류: 빈 요청 InvalidArgument, 요청이 언어 표에 없음 Unsupported(짝이 없어도 같다), 행 언어가
    // 매니페스트 검증(LZ5d2a — CheckLocalizedAssetCulture Valid)에 맞지 않음·(원본, 언어) 순이 아님
    // CorruptData(검증한 매니페스트면 생기지 않는다), 한 원본에서 사슬에 맞는 폴더가
    // MaxTextCultureChain보다 많음 CapacityExceeded(비교형이 같은 폴더를 여럿 둔 판 — 예 ko·ko-ZZ·
    // ko-Zzzz… 아홉 개. 고를 판이 하나뿐이어도 표 전체가 실패한다 — 조용히 하나를 버리지 않는다),
    // 할당 실패.
    Result<void> Build(Span<const CookedManifestLocalizedVariant> pairs,
                       const CultureTag& requested) noexcept;

    // Build(pairs, requested)와 같되 typeCultures에 있는 타입의 원본은 그 언어로 판을 고른다. 그
    // 언어의 판이 없으면 원본이다(requested의 판으로 가지 않는다 — 영어 음성을 골랐는데 한국어
    // 음성이 나오지 않게). pseudo 언어인 타입은 원본이다. entries는 원본의 타입을 찾는 매니페스트
    // 항목이다(AssetId 엄격 오름차순 — CookedManifest::entries). 뷰는 모두 이 호출 동안만 빌린다.
    //
    // 예(화면 ko, 음성 en):
    //   const AssetTypeCulture voices[] = {{TypeIdOf<SoundWave>(), english}};
    //   auto built = redirects.Build(pairs, korean, voices, manifest.entries.View());
    //
    // 오류(실패하면 앞 내용 그대로다): 위 Build의 오류(typeCultures의 언어도 requested와 같은
    // 검사를 받는다), 같은 타입이 두 번 InvalidArgument, typeCultures가 있는데 짝의 원본이
    // entries에 없음 CorruptData.
    Result<void> Build(Span<const CookedManifestLocalizedVariant> pairs,
                       const CultureTag& requested, Span<const AssetTypeCulture> typeCultures,
                       Span<const CookedManifestEntry> entries) noexcept;

    // 빈 표로 만든다(모든 원본을 그대로 쓴다).
    void Clear() noexcept;

    // source의 판이다. 표에 없으면 source 그대로다. 할당하지 않는다.
    AssetId Resolve(AssetId source) const noexcept;

    // 표의 행이다(원본 GuidLess 순 — 상태 표·시험용). 다음 Build·Clear까지 유효하다.
    Span<const LocalizedAssetRedirect> Entries() const noexcept {
        return entries_.View();
    }

private:
    Allocator* allocator_;
    Array<LocalizedAssetRedirect> entries_;
};

} // namespace rocks
