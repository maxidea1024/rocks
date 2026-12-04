## 9. 범위 밖과 채택하지 않은 UE 요소

### 9.1 채택하지 않은 UE 요소

- Bink Audio·RAD Audio 코덱, Vorbis 런타임 디코더(AD6).
- libsndfile(AD13).
- 레거시 `FIOSAudioDevice`, XAudio2 backend.
- `EAudioDeviceScope`의 장치 참조 계수 핸들(`FAudioDeviceHandle`) 공개 — Rocks는 `AudioEngineSubsystem`이 소유하고 World는 id만 쓴다.
- 다채널 `_L`·`_R` 분리 파일 임포트.
- `USynthComponent`(procedural은 `SoundGenerator` source 입력으로 — AU10). Synthesis 플러그인의 신스 컴포넌트 5종(`UGranularSynth`·`UModularSynthComponent`·`USynthComponentMonoWaveTable`·`USynthComponentToneGenerator`·`USynthSamplePlayer`)도 같은 길로, 신스를 `SoundGenerator` 구현으로 만들어 `AudioComponent`가 재생한다([컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9.5절).

### 9.2 범위 밖

- 콘솔 플랫폼 backend·코덱(UE 클론에도 없다).
- AudioLink(외부 오디오 미들웨어 연결), VoIP·음성 채팅(네트워크 단계 뒤).
- UE 실험 기능: Subsonic, `IAudioMixerGeneratorSource`, AudioChannelAgnosticCore, Harmonix.
- Interchange 오디오 번역기.
- 형상 기반 자동 음향(레이 트레이싱 울림 계산). 필요하면 AU10 공간화 확장 위 후속 항목.
- 오디오 분석(AudioSynesthesia) 기능.

### 9.3 후속 설계로 둔 것

- convolution(3.56절): SIMD FFT·곱셈합, P > B의 분할 곱셈합을 호출들에 나누기(최악 블록 몰림), 비동기 효과 생성(준비 전 wet 무음), 버스 효과 슬롯 단위 교차 페이드, IR 정규화 제안값 표시(에디터) — AudioBench 측정 뒤 정한다.
- Android에서 AudioBench 측정을 돌리는 실행 형태(콘솔 Program 실행 경로가 없다 — Sandbox 앱 모드 등, 3.50.10절). 정해지면 Android 실시간 등급 판단(AU9d2)을 그 결과로 한다.
