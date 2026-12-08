#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <AudioAssets/ImpulseResponseData.h>
#include <AudioAssets/SoundClip.h>

// convolution 리버브의 임펄스 응답(IR) 에셋이다(Docs/Design/AudioSystem 3.56.4절, UE
// UAudioImpulseResponse 대응). 필드는 셋이다.
// - 임포트 결과(channelCount·sampleRate·frameCount·samples): 임포터가 매번 전부 쓴다. samples는
//   float32 planar LE bulk(채널마다 이어 담음)이고 에디터·쿠킹 패키지가 같다(쿠킹은 그대로 싣는다).
// - 사용자 설정(normalizationVolumeDb·trueStereo): 임포터가 건드리지 않는다.
// - 실행 데이터: 올린 표본(LoadSamples·SetSamples)과 스냅숏(MakeRef)이다.
//
// 사용 예(프리셋 값 만들기 — 표본은 로드 때 올린다):
//   (void)ir.LoadSamples(allocator, reader, context);
//   auto ref = ir.MakeRef();   // 표본을 복사하지 않는 불변 스냅숏
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. 스냅숏은 불변이라 어느
// 스레드에서나 읽는다(마지막 참조는 스레드 안전 allocator로 놓인다).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ImpulseResponse final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ImpulseResponse(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    // --- 사용자 설정 ---

    // 정규화 값(dB, [MinImpulseNormalizationDb, MaxImpulseNormalizationDb])이다(UE
    // NormalizationVolumeDb — 자동 정규화는 없다).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset", DisplayName = "Normalization Volume (dB)",
                   Min = -60, Max = 15)
    float normalizationVolumeDb = DefaultImpulseNormalizationDb;
    // true stereo IR이다(2채널 = mono→true stereo, 4 = 출력 2, 8 = 출력 4 — 그 밖 채널에서는
    // 스냅숏이 InvalidArgument, UE bTrueStereo).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset",
                   EnableIf = "channelCount == 2 || channelCount == 4 || channelCount == 8")
    bool trueStereo = false;

    // --- 임포트 결과 ---

    ROCKS_PROPERTY(DisplayOnly, Category = "Info") uint32 channelCount = 0;
    ROCKS_PROPERTY(DisplayOnly, Category = "Info") uint32 sampleRate = 0;
    ROCKS_PROPERTY(DisplayOnly, Category = "Info") uint32 frameCount = 0;
    // float32 planar LE 표본 bulk다(에디터·쿠킹이 같다).
    ROCKS_PROPERTY() BulkDataRef samples;

    // 표본을 바꾸고 channelCount·sampleRate·frameCount를 그 표본으로 채운다(메모리 생성 — 시험·
    // Sandbox). null은 지움이다(형식 필드는 0이 된다). 이미 만든 스냅숏은 앞 표본을 그대로 쓴다.
    void SetSamples(SharedPtr<const ImpulseResponseSamples> loaded) noexcept;

    // samples bulk를 읽어 표본을 올린다(에디터·쿠킹 실행 공용 — reader는 그 패키지의 bulk byte를
    // 준다). 같은 bulk 내용·형식 필드로 이미 올렸으면 아무것도 하지 않는다. 오류: bulk 없음·reader
    // null NotReady, ImpulseResponseSamples::TryDecode의 오류, reader 오류. 실패하면 앞 표본을
    // 둔다.
    Result<void> LoadSamples(Allocator& allocator, SoundBulkReader reader, void* context) noexcept;

    // 올린 표본이다(없으면 null).
    const SharedPtr<const ImpulseResponseSamples>& Samples() const noexcept {
        return loaded_;
    }

    // 스냅숏이다(3.56.4절). 표본·설정이 지난 스냅숏과 같으면 같은 참조를 돌려준다(엔진이 효과를
    // 다시 만들지 않는다). 오류: 표본 없음(로드 전) NotReady, 규칙 밖 trueStereo·범위 밖
    // normalization InvalidArgument, 할당 실패 OutOfMemory.
    Result<ImpulseResponseRef> MakeRef() const noexcept;

private:
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() SharedPtr<const ImpulseResponseSamples> loaded_;
    // LoadSamples로 올린 bulk(SetSamples면 빈 값)다.
    ROCKS_NATIVE() BulkDataRef loadedBulk_;
    ROCKS_NATIVE() mutable ImpulseResponseRef ref_;
};

} // namespace rocks
