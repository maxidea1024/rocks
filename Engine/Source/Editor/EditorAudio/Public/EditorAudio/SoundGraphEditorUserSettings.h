#pragma once

#include <EditorAudio/SoundScopeTrigger.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// SoundGraph 편집기의 사용자 설정이다(Docs/Design/AudioSystem 3.60b.5·3.60c.6절). Editor
// Preferences의 Sound Graph Editor 절에 서고, 바꾼 값은 사용자
// 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. EditorAudio 모듈이 RegisterSettings로
// 등록하고 SoundGraphEditorPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SoundGraphEditor"),
             DisplayName = "Sound Graph Editor",
             Help = "How the sound graph editor shows a playing graph.")
struct SoundGraphEditorUserSettings {
    ROCKS_GENERATED_BODY()

    // 재생하는 동안 연결선에 소리와 값을 보인다(UE bAnimateConnections). 툴바 Wires 메뉴가 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Graph", DisplayName = "Animate Wires",
                   Help = "Shows sound levels and values on the wires while the graph plays.")
    bool animateWires = true;

    // Analyzers 탭에 보일 분석기다. 툴바 Analyzers 메뉴가 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers", DisplayName = "Show Meter",
                   Help = "Shows the level of each channel in the Analyzers tab.")
    bool showMeter = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers", DisplayName = "Show Oscilloscope",
                   Help = "Shows the waveform in the Analyzers tab.")
    bool showOscilloscope = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers", DisplayName = "Show Spectrum",
                   Help = "Shows the level of each frequency in the Analyzers tab.")
    bool showSpectrum = true;

    // 오실로스코프가 보일 시간이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers",
                   DisplayName = "Oscilloscope Time in Milliseconds", Min = 1, Max = 100,
                   Help = "The length of the waveform that the oscilloscope shows.")
    float scopeWindowMs = 10.0f;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers", DisplayName = "Oscilloscope Trigger",
                   Help = "Starts the waveform where the first channel crosses the threshold, so "
                          "that a steady sound stands still.")
    SoundScopeTrigger scopeTrigger = SoundScopeTrigger::Rising;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Analyzers",
                   DisplayName = "Oscilloscope Trigger Threshold", Min = -1, Max = 1,
                   Help = "The sample value that the trigger looks for.")
    float scopeThreshold = 0.0f;
};

} // namespace rocks::editor
