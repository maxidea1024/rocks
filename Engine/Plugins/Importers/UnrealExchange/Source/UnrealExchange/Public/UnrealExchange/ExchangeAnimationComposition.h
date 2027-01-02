#pragma once

#include <AnimationTools/AnimationCompositionImportSpec.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Curves/TangentCurve.h>
#include <Object/ObjectRegistry.h>
#include <UnrealExchange/ExchangeMeshSource.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 AnimMontage → 컴포지션 임포트 명세 변환이다(Docs/Design/UnrealExchange 21.6절). A2f 임포터
// unreal_anim_montage가 문서를 검사한 뒤 이 변환으로 AnimationCompositionImportSpec을 만들어
// ImportAnimationComposition에 넘긴다.
//
// 사용 예(A2f 임포터 안):
//   ExchangeAnimationCompositionInput input{&asset, &options->references, &context.Registry(),
//                                           context.Access()};
//   ExchangeAnimationComposition composition(allocator);
//   ExchangeMeshFailure failure;
//   if (auto built = composition.Build(input, failure); !built) { ... }
//   return ImportAnimationComposition(context, output, composition.Spec());
namespace rocks {

struct ExchangeAnimationCompositionInput {
    // AnimMontage 교환 에셋(Ready)이다.
    const ExchangeAsset* asset = nullptr;
    // 참조로 걸 대상이다(스켈레톤·클립·블렌드 커브).
    const OrderedMap<String, AssetId>* references = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
};

// 변환 결과다. Spec()은 이 객체와 input.asset이 살아 있는 동안 유효하다. 복사·이동하지 않는다.
class ROCKS_UNREALEXCHANGE_API ExchangeAnimationComposition {
public:
    explicit ExchangeAnimationComposition(Allocator& allocator) noexcept;
    ExchangeAnimationComposition(const ExchangeAnimationComposition&) = delete;
    ExchangeAnimationComposition& operator=(const ExchangeAnimationComposition&) = delete;

    // input으로 명세를 만든다: 설정 번역(ExchangeAnimMontageSettings.h 표) → 슬롯 트랙·세그먼트 →
    // 섹션 → 커브 → 이벤트 → 재생 설정. replaceSettingsOnReimport는 참이다. 한 객체에 한 번만
    // 부른다.
    //
    // ParentAsset이 references에 있으면 파생 컴포지션의 명세를 만든다(21.9절): 스켈레톤, 부모, 바꿀
    // 클립. 트랙, 섹션, 이벤트, 커브는 UE가 부모에서 복사한 사본이라 넣지 않는다. UE가 복사하지
    // 않는 설정(블렌드의 mode와 boneProfile, autoBlendOut, timeStretchCurve)은 명세에 남긴다.
    // 서비스는 쓰지 않고, 부르는 쪽이 부모와 견준다. 부모가 references에 없으면 독립 컴포지션의
    // 명세다.
    //
    // 경고(UnsupportedSetting, detail = 표 행 번호): 번역의 경고, 메타데이터가 있거나 없는 섹션을
    // 가리켜 연결을 끊은 섹션마다 CompositeSections(key = 섹션 이름), 커브 없는 Custom 블렌드를
    // Linear로 바꿈 BlendIn·BlendOut, 다른 스켈레톤의 블렌드 프로필을 비움
    // BlendProfileIn·BlendProfileOut, 옮겨지지 않은 클립을 가리켜 뺀 바꾸기마다
    // AssetMappingTable(key = 그 클립의 경로).
    //
    // 오류(failure.code·detail — 세그먼트 번호는 모든 트랙을 이어 센다): 호출 계약(asset·registry
    // 없음, AnimMontage가 아님, 두 번 부름) InvalidSource / InvalidArgument, 덤프 형식
    // CorruptBundle / CorruptData(슬롯 트랙·섹션·커브·이벤트 — 그 배열 번호, 세그먼트 — 세그먼트
    // 번호, 설정 — 행 번호), 클립이 빈 세그먼트 InvalidSource / CorruptData(세그먼트 번호), 클립이
    // AnimSequence가 아닌 세그먼트 UnsupportedAsset / Unsupported(세그먼트 번호), references에 없는
    // 클립 MissingDependency / NotFound(세그먼트 번호), 번역 값 종류 위반 InvalidSource /
    // CorruptData, 코드 결함·할당 오류는 그 오류(코드 None).
    Result<void> Build(const ExchangeAnimationCompositionInput& input,
                       ExchangeMeshFailure& failure) noexcept;

    const AnimationCompositionImportSpec& Spec() const noexcept {
        return spec_;
    }

    Span<const ExchangeSettingWarning> Warnings() const noexcept {
        return warnings_.View();
    }

private:
    friend struct ExchangeAnimationCompositionBuilder;

    Allocator* allocator_;
    bool started_ = false;
    JsonDocument translated_;
    // 모든 트랙의 세그먼트를 이어 둔 것이다. 트랙의 span은 다 읽은 뒤 잇는다.
    Array<CompositionImportSegment> segments_;
    Array<CompositionImportTrack> tracks_;
    // 트랙마다의 세그먼트 수다.
    Array<usize> segmentCounts_;
    Array<CompositionImportSection> sections_;
    Array<TangentCurve> curveValues_;
    Array<ClipImportCurve> curves_;
    Array<ClipImportEvent> events_;
    Array<StringView> eventTracks_;
    Array<CompositionImportSubstitution> substitutions_;
    Array<ExchangeSettingWarning> warnings_;
    AnimationCompositionImportSpec spec_;
};

} // namespace rocks
