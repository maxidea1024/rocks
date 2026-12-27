#pragma once

#include <AnimationTools/AnimationBlendImportSpec.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <UnrealExchange/ExchangeMeshSource.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 Blend Space(BlendSpace, BlendSpace1D, AimOffsetBlendSpace, AimOffsetBlendSpace1D) →
// 애니메이션 블렌드 임포트 명세 변환이다(Docs/Design/UnrealExchange 23.6절). A2f 임포터
// unreal_blend_space가 문서를 검사한 뒤 이 변환으로 AnimationBlendImportSpec을 만들어
// ImportAnimationBlend에 넘긴다.
//
// 사용 예(A2f 임포터 안):
//   ExchangeAnimationBlendInput input{&asset, &options->references, &context.Registry(),
//                                     context.Access()};
//   ExchangeAnimationBlend blend(allocator);
//   ExchangeMeshFailure failure;
//   if (auto built = blend.Build(input, failure); !built) { ... }
//   return ImportAnimationBlend(context, output, blend.Spec());
namespace rocks {

// 애니메이션 블렌드로 옮기는 교환 클래스면 참이다.
ROCKS_UNREALEXCHANGE_API bool IsExchangeBlendSpace(ExchangeClass type) noexcept;

struct ExchangeAnimationBlendInput {
    // Blend Space 교환 에셋(Ready)이다.
    const ExchangeAsset* asset = nullptr;
    // 참조로 걸 대상이다(스켈레톤·클립·미리 보기 메시).
    const OrderedMap<String, AssetId>* references = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
};

// 변환 결과다. Spec()은 이 객체와 input.asset이 살아 있는 동안 유효하다. 복사·이동하지 않는다.
class ROCKS_UNREALEXCHANGE_API ExchangeAnimationBlend {
public:
    explicit ExchangeAnimationBlend(Allocator& allocator) noexcept;
    ExchangeAnimationBlend(const ExchangeAnimationBlend&) = delete;
    ExchangeAnimationBlend& operator=(const ExchangeAnimationBlend&) = delete;

    // input으로 명세를 만든다: 설정 번역(ExchangeBlendSpaceSettings.h 표) → 축 → 표본 → 재생 설정 →
    // 편집기 전용 값.
    // replaceSettingsOnReimport는 참이다. 한 객체에 한 번만 부른다.
    //
    // 경고(UnsupportedSetting, detail = 표 행 번호): 번역의 경고, UE가 재생하지 않는 표본을 뺄
    // 때마다 SampleData(key = 클립 경로, 클립이 없으면 "SampleData"), 반전하는 표본이 있고 반전
    // 표가 있으면 MirrorDataTable 하나, 1보다 작은 눈금 수를 1로 바꿈 BlendParameters, 이름이
    // 없거나 겹친 본의 속도를 뺌 ManualPerBoneOverrides 하나, 다른 스켈레톤의 프로필을 비움
    // PerBoneBlendProfile, 감싸는 축에 재생 속도를 맞추지 않게 함
    // AxisToScaleAnimation·ScaleAnimation, 엔진에 없는 분석 함수(UE 플러그인의 것)를 재지 않게 함
    // AnalysisProperties(key = 함수 이름). references에 없는 미리 보기 메시와 바탕 클립은 비우고
    // MissingUnrealDependency(detail = 표 행 번호, key = 경로)를 낸다.
    //
    // 오류(failure.code·detail): 호출 계약(asset·registry 없음, Blend Space가 아님, 두 번 부름)
    // InvalidSource / InvalidArgument, 덤프 형식 CorruptBundle / CorruptData(축 수가 클래스와
    // 다르거나 표본이 배열이 아님 — 0, 표본 — 표본 번호, 설정과
    // 분석 — 행 번호), references에 없는 클립
    // MissingDependency / NotFound(표본 번호), 번역 값 종류 위반 InvalidSource / CorruptData, 코드
    // 결함·할당 오류는 그 오류(코드 None).
    Result<void> Build(const ExchangeAnimationBlendInput& input,
                       ExchangeMeshFailure& failure) noexcept;

    const AnimationBlendImportSpec& Spec() const noexcept {
        return spec_;
    }

    Span<const ExchangeSettingWarning> Warnings() const noexcept {
        return warnings_.View();
    }

private:
    friend struct ExchangeAnimationBlendBuilder;

    Allocator* allocator_;
    bool started_ = false;
    JsonDocument translated_;
    Array<BlendImportAxis> axes_;
    Array<BlendImportSample> samples_;
    Array<BlendImportBoneSpeed> boneSpeeds_;
    Array<BlendImportAnalysis> analysis_;
    Array<ExchangeSettingWarning> warnings_;
    AnimationBlendImportSpec spec_;
};

} // namespace rocks
