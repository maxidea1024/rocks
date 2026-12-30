#pragma once

#include <AssetRuntime/BulkData.h>
#include <AudioAssets/Modulation/ControlModulator.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/SignalBus/SignalBus.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/WaveTableBank.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRefArray.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>

// SoundGraph 에셋이다(Docs/Design/AudioSystem 3.57.7·3.57.18절, UE UMetaSoundSource 대응).
// 필드는 넷이다.
// - 사용자 설정: oneShot(UE OneShot interface — 참이면 OnFinished에서 끝나는 소리)과 SoundSource
//   공통 값.
// - EditorOnly 문서·배치: 노드 그래프 문서(도메인 `Sound`)다. 편집 도구가 바꾸고 컴파일한다.
// - 컴파일 결과: program(프로그램 byte bulk — SoundGraphProgramFormat)과 clips(프로그램 clip 표 =
//   SoundClip 하드 참조, 그 순서). 편집 도구가 문서를 컴파일해 쓰고 쿠킹 처리기가 다시 컴파일해
//   쓴다.
// - 실행 데이터: 올린 프로그램 byte와 그 byte·clip PCM으로 읽은 프로그램 스냅숏(재생 팩토리).
//
// 사용 예(쿠킹 실행 — 로드 뒤):
//   (void)graph.LoadProgram(allocator, reader, context);
//   auto playable = graph.MakePlayable(allocator, registry, access);   // clip PCM이 준비된 뒤
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. 프로그램 스냅숏은 불변이라 어느
// 스레드에서나 읽는다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_SOUNDGRAPH_API SoundGraph final : public SoundSource {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundGraph(Allocator& allocator) noexcept
        : SoundSource(allocator),
#if ROCKS_WITH_EDITOR_DATA
          document(allocator), layout(allocator),
#endif
          clips(allocator), modulators(allocator), modulationParameters(allocator),
          signalBuses(allocator), waveTableBanks(allocator), allocator_(&allocator),
          programBytes_(allocator), clipSnapshots_(allocator) {
    }

    // --- 사용자 설정 ---

    // OnFinished에서 끝나는 소리다(UE 새 MetaSound Source 기본 OneShot). 거짓이면 Stop까지 도는
    // loop 그래프다(가상화 대상 — 3.57.8절).
    ROCKS_PROPERTY(Edit, Category = "Sound",
                   Help = "The sound ends when the graph triggers On Finished. When off, the graph "
                          "loops until stopped.")
    bool oneShot = true;

    // --- 편집 문서 ---

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
#endif

    // --- 컴파일 결과 ---

    // 프로그램 byte(SoundGraphProgramFormat)다.
    ROCKS_PROPERTY() BulkDataRef program;
    // 프로그램 clip 표다(하드 참조 — 쿠킹 의존·로드 순서가 따라온다).
    ROCKS_PROPERTY() ObjectRefArray<SoundClip> clips;
    // 프로그램 모듈레이터 표·모듈레이션 매개변수 표다(하드 참조 — 3.57.44절 f7c). 재생 스냅숏이
    // 이 순서로 값을 싣는다.
    ROCKS_PROPERTY() ObjectRefArray<ControlModulator> modulators;
    ROCKS_PROPERTY() ObjectRefArray<ControlParameter> modulationParameters;
    // 프로그램 신호 버스 표다(하드 참조 — 3.57.44절 f7d).
    ROCKS_PROPERTY() ObjectRefArray<SignalBus> signalBuses;
    // 프로그램 WaveTable bank 표다(하드 참조 — 3.57.47절 f10d). 재생 스냅숏이 이 순서로 bank를
    // 싣는다.
    ROCKS_PROPERTY() ObjectRefArray<WaveTableBank> waveTableBanks;

    // 프로그램 byte를 바꾼다(메모리 생성·편집 도구 — 시험·Tryout). 이미 만든 재생은 앞 프로그램으로
    // 돈다. 오류: 할당 실패(앞 byte를 둔다).
    Result<void> SetProgramBytes(Span<const uint8> bytes) noexcept;

    // program bulk를 읽어 byte를 올린다(에디터·쿠킹 실행 공용). 같은 bulk 내용이면 아무것도 하지
    // 않는다. 오류: bulk 없음·reader null NotReady, reader 오류, 할당 실패(앞 byte를 둔다).
    Result<void> LoadProgram(Allocator& allocator, SoundBulkReader reader, void* context) noexcept;

    // 올린 프로그램 byte다(없으면 빈 span).
    Span<const uint8> ProgramBytes() const noexcept {
        return programBytes_.View();
    }

protected:
    // 프로그램 byte가 없으면 NotReady다(원본은 FillPlayableReferences가 채운다).
    Result<void> FillPlayable(SoundPlayable& playable) const noexcept override;

    // clips를 찾아 PCM 스냅숏을 모으고 byte를 그 PCM으로 읽어 재생 팩토리를 채운다(같은 byte·같은
    // PCM이면 앞 팩토리). 모듈레이터·매개변수 표는 재생마다 새 스냅숏(generatorModulation)이고
    // 신호 버스·WaveTable bank 표도 재생마다 스냅숏이다(bank는 WaveTableBank::MakeRef — 표가
    // 올라와 있어야 한다).
    // 오류: clip·모듈레이터·매개변수·신호 버스·bank 객체를 찾지 못함·표 수가 프로그램과 다름
    // InvalidArgument (Warning), clip PCM·bank 표가 아직 없음 NotReady (Warning — 원인 칸),
    // 프로그램 byte 오류(ReadSoundGraphProgram — Warning), 모듈레이터 스냅숏 오류(MakeRef), 할당
    // 실패.
    Result<void> FillPlayableReferences(SoundPlayable& playable, Allocator& allocator,
                                        ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept override;

private:
    // WaveTable bank 표 스냅숏을 playable에 싣는다(factory_가 있어야 한다 — 3.57.47절 f10d3).
    Result<void> FillWaveTableBanks(SoundPlayable& playable, Allocator& allocator,
                                    ObjectRegistry& registry,
                                    const ObjectAccessContext& access) const noexcept;
    // 신호 버스 표를 playable에 싣는다(factory_가 있어야 한다).
    Result<void> FillSignalBuses(SoundPlayable& playable, Allocator& allocator,
                                 ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept;
    // 모듈레이터·매개변수 표 스냅숏을 playable에 싣는다(factory_가 있어야 한다).
    Result<void> FillModulation(SoundPlayable& playable, Allocator& allocator,
                                ObjectRegistry& registry,
                                const ObjectAccessContext& access) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() Array<uint8> programBytes_;
    // LoadProgram으로 올린 bulk(SetProgramBytes면 빈 값)다.
    ROCKS_NATIVE() BulkDataRef loadedBulk_;
    // byte가 바뀔 때마다 오르는 번호다(팩토리 캐시 판정).
    ROCKS_NATIVE() uint64 programRevision_ = 0;
    // 마지막으로 만든 팩토리와 그 byte 번호·clip 표(원본·cue)다.
    ROCKS_NATIVE() mutable SharedPtr<soundgraph::SoundGraphGeneratorFactory> factory_;
    ROCKS_NATIVE() mutable uint64 factoryRevision_ = 0;
    ROCKS_NATIVE() mutable Array<soundgraph::SoundGraphClip> clipSnapshots_;
};

} // namespace rocks
