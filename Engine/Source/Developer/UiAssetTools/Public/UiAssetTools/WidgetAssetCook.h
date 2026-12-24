#pragma once

#include <AssetCooker/CookProcessor.h>

// WidgetAsset 쿠킹 처리기다(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md "쿠킹"):
// WidgetAsset::Compile(검증만 — 템플릿은 버린다)이 성공하면 기본처럼 에디터 객체 그래프를 쿠킹
// 패키지로 쓰고, 실패하면 쿠킹 실패 진단 InvalidWidgetAsset(detail = RUI 코드 번호, 코드가 없는
// 실패는 0)으로 그 에셋을 게시하지 않는다(Error 로그에 validate --ui와 같은 꼴의 줄). 이벤트 결합이
// 있는 에셋은 이벤트 카탈로그가 없어 검사하지 못하므로 Warning 뒤 쓴다.
//
// 위젯 에셋의 Soft 의존(목록 엔트리·스타일 시트·이미지)은 프로파일의 cookSoftReferences와 관계없이
// 늘 함께 쿠킹한다(53.9.2절 7항 — 빠지면 화면이 실행 때 만들어지지 않거나 그림이 빈다).
//
// 사용 예(제품 처리기 묶음):
//   WidgetAssetCookProcessor widgets;
//   (void)RegisterWidgetAssetCookProcessor(&widgets, table);
namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId WidgetAssetCookProcessorId{
    Guid{0x5549574941534354ull, 0x0000000000000001ull},
    Guid{0x5549574941535652ull, 0x0000000000000001ull}};

class ROCKS_UIASSETTOOLS_API WidgetAssetCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return WidgetAssetCookProcessorId;
    }

    // Soft 의존이면 Follow다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;
    Result<void> Cook(CookContext& context) const noexcept override;
};

// state(WidgetAssetCookProcessor*)를 WidgetAsset 형식에 등록한다(CookProcessorSetup 꼴). 오류:
// state null InvalidArgument, 표 등록 오류.
ROCKS_UIASSETTOOLS_API Result<void>
RegisterWidgetAssetCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
