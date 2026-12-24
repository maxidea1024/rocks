#include "../Private/SoundGraphEditorPreferences.h"
#include "../Private/SoundGraphPinText.h"
#include "../Private/SoundGraphPinValues.h"
#include "SoundGraphLiveTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAudio/EditorAudio.module.generated.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/TextContext.h>
#include <Platform/File.h>
#include <Platform/Process.h>

// 재생 중인 그래프의 값을 핀 툴팁과 연결선에 보이는 시험이다(Docs/Design/AudioSystem 3.60b.5절):
// 타입 이름과 값의 글, 소리 크기, 재생 앞뒤의 툴팁, 연결선 띠와 토글, 화면 밖 핀, 설정 저장. 장치는
// Null Manual이고 화면 시계는 수동이다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_pin_values_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using soundgraph::SoundGraphProbeReading;
using soundgraph::SoundPinType;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// 조건을 기다리는 프레임 상한과, 울림 사이의 조용한 때 안에 드는 프레임 수다.
constexpr uint32 TriggerFrameLimit = 2000;
constexpr uint32 TriggerQuietFrames = SettleFrames;
constexpr uint32 PinRegistryTag = 0x53475056;
constexpr StringView PinProjectName = "Game";

bool Shows(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    const auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

bool HasValueLine(const Text& text) noexcept {
    SourceTextContextProvider source;
    const auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View().Contains("\n");
}

// Repeat Out 설명이 말하는 울린 수다. 읽지 못하면 상한이다.
constexpr uint32 TriggerCountLimit = 64;

uint32 TriggeredTimes(const Text& text) noexcept {
    for (uint32 count = 0; count < TriggerCountLimit; ++count) {
        char storage[64];
        FixedStringBuilder expected{Span<char>(storage)};
        expected.AppendFormat("Repeat Out (Trigger)\nTriggered {} {}", count,
                              count == 1 ? StringView("time") : StringView("times"));
        if (Shows(text, expected.View())) {
            return count;
        }
    }

    return TriggerCountLimit;
}

SoundGraphProbeReading ReadingOf(SoundPinType type) noexcept {
    SoundGraphProbeReading reading;
    reading.type = type;
    reading.hasValue = true;
    return reading;
}

struct ValueScene : LiveScene {
    using LiveScene::LiveScene;

    // 그래프를 열고 노드 전체가 보이게 한다.
    bool Open() noexcept {
        if (!ready || !Register() || !OpenRampGraph()) {
            return false;
        }

        nodegraph::GraphCommandList move(allocator);
        for (uint64 node = 1; node <= 4; ++node) {
            nodegraph::NodeLayout layout(allocator);
            layout.node = Guid{SoundNodeHigh, node};
            layout.position = {static_cast<float>(node) * 260.0f, 0.0f};
            if (!move.SetLayout(SoundMainGraph, layout.node, layout)) {
                return false;
            }
        }

        if (!Edit(move)) {
            return false;
        }

        Run(2);
        Canvas().FitAll();
        Run(2);
        Array<nodegraph::GraphEdge> visible(allocator);
        return Canvas().CollectVisibleWires(visible) && visible.Size() == EdgeCount();
    }

    // 셸 프레임이다. 화면 시계도 간다.
    void Run(uint32 count, double seconds = FrameSeconds) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            clock.Advance(seconds);
            app.BeginFrame();
            preview.Frame();
            registration.Tick();
            CHECK(Paint());
        }
    }

    Text Describe(Guid node, StringView pin, nodegraph::PinDirection direction) noexcept {
        return window->PinValues().DescribePin({node, preview.sounds.Intern(pin), direction});
    }

    Text DescribeOutput(Guid node, StringView pin) noexcept {
        return Describe(node, pin, nodegraph::PinDirection::Output);
    }

    float Signal(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = preview.sounds.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = preview.sounds.Intern(toPin);
        return Canvas().PaintedWireSignal(edge);
    }

    float ClipSignal() noexcept {
        return Signal(PlayerNode, "Out 0", GainNode, "In");
    }

    bool HoverOutput(Guid node) noexcept {
        const editor::GraphNodeElement* element = Canvas().FindNodeElement(node);
        if (element == nullptr || element->Layout().outputs.IsEmpty()) {
            return false;
        }

        const Vec2 panel = Canvas().View().GraphToPanel(
            element->GraphPosition() + element->Layout().outputs[0].widget.Center());
        const auto bounds = Canvas().GetGeometry().WindowBounds();
        ui::PointerEvent event{ui::PointerEventType::Move,
                               bounds ? bounds.Value().min + panel : Vec2{}};
        return bounds && app.RoutePointer(event).IsOk() && Canvas().HoveredPin().HasValue();
    }

    bool ToggleWires() noexcept {
        return content.commands->Execute(editor::SoundGraphEditorAnimateWiresCommand);
    }
};

// EditorAudio의 설정을 등록한 config 문맥이다. 사용자 폴더는 현재 폴더 아래고 끝나면 지운다.
struct PreferencesConfig {
    explicit PreferencesConfig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PinRegistryTag, 1}, OptionsOf(names)), root(allocator) {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = PinProjectName;
        made = root.TryAppendFormat("rocks-sound-graph-preferences-{}",
                                    static_cast<uint64>(platform::CurrentProcessId())) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
        options.userDataDir = root.View();
        REQUIRE(made && names.Initialize());
        REQUIRE(generated::EditorAudio::RegisterModuleTypes(registration));
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<editor::SoundGraphEditorUserSettings>());
        REQUIRE(config->Sync());
    }

    ~PreferencesConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    StringBuilder<> root;
    UniquePtr<config::ConfigContext> config;
    bool made = false;
};

} // namespace

// 타입의 이름과 타입마다의 값이다.
TEST(EditorAudio_SoundPinText) {
    for (uint32 type = 0; type < soundgraph::SoundPinTypeCount; ++type) {
        CHECK(!editor::SoundPinTypeText(static_cast<SoundPinType>(type)).IsEmpty());
    }

    CHECK(Shows(editor::SoundPinTypeText(SoundPinType::Float), "Float"));
    CHECK(Shows(editor::SoundPinTypeText(SoundPinType::ClipArray), "Clip Array"));
    CHECK(Shows(editor::SoundPinTypeText(SoundPinType::WaveTableBank), "WaveTable Bank"));

    const auto shows = [](const SoundGraphProbeReading& reading, StringView expected) noexcept {
        return Shows(editor::SoundPinValueText(reading, Text()), expected);
    };
    SoundGraphProbeReading reading = ReadingOf(SoundPinType::Float);
    reading.number = 0.25;
    CHECK(shows(reading, "0.2500"));
    reading.type = SoundPinType::Time;
    CHECK(shows(reading, "0.2500 s"));
    reading.type = SoundPinType::Audio;
    reading.number = 1.0;
    CHECK(shows(reading, "0.0 dB"));
    reading.number = 0.0;
    CHECK(shows(reading, "Silent"));
    reading = ReadingOf(SoundPinType::Int);
    reading.integer = -7;
    CHECK(shows(reading, "-7"));
    reading = ReadingOf(SoundPinType::Bool);
    CHECK(shows(reading, "False"));
    reading.integer = 1;
    CHECK(shows(reading, "True"));
    reading.type = SoundPinType::FloatArray;
    CHECK(shows(reading, "1 item"));
    reading.integer = 3;
    CHECK(shows(reading, "3 items"));
    reading = ReadingOf(SoundPinType::Trigger);
    CHECK(shows(reading, "Triggered 0 times"));
    reading.triggers = 1;
    CHECK(shows(reading, "Triggered 1 time"));
    reading = ReadingOf(SoundPinType::String);
    CHECK(shows(reading, "\"\""));
    reading.text[0] = '{';
    reading.textBytes = 1;
    CHECK(shows(reading, "\"{\""));
    reading = ReadingOf(SoundPinType::Clip);
    CHECK(shows(reading, "None"));
    CHECK(Shows(editor::SoundPinValueText(reading, Text::FromValue("Ramp")), "Ramp"));
    CHECK(editor::SoundPinValueText(ReadingOf(SoundPinType::WaveTable), Text()).IsEmpty());
    CHECK(editor::SoundPinValueText(SoundGraphProbeReading{}, Text()).IsEmpty());
}

// 소리 크기는 dB로 편다.
TEST(EditorAudio_SoundPinSignalLevel) {
    CHECK(editor::SoundPinSignalLevel(1.0) == 1.0f && editor::SoundPinSignalLevel(4.0) == 1.0f);
    CHECK(editor::SoundPinSignalLevel(0.0) == 0.0f);
    CHECK(editor::SoundPinSignalLevel(0.001) == 0.0f);
    // -24 dB는 가운데다.
    CHECK(math::Abs(editor::SoundPinSignalLevel(0.0630957) - 0.5f) < 0.001f);
}

// 재생 전과 뒤에는 이름과 타입만, 재생 중에는 값도 보인다. 연결선은 소리의 크기만큼 굵다.
TEST(EditorAudio_SoundGraphPinValues) {
    ValueScene scene("sound-graph-pin-values", "sound-graph-pin-values-engine");
    REQUIRE(scene.Open());
    CHECK(Shows(scene.DescribeOutput(GainNode, "Out"), "Out (Audio)"));
    CHECK(Shows(scene.Describe(GainNode, "In", nodegraph::PinDirection::Input), "In (Audio)"));
    CHECK(scene.DescribeOutput(GainNode, "Missing").IsEmpty());
    CHECK(scene.ClipSignal() == 0.0f && !scene.registration.NeedsFrames());

    REQUIRE(scene.Play());
    scene.Run(SettleFrames * 4);
    CHECK(HasValueLine(scene.DescribeOutput(GainNode, "Out")));
    // 입력 핀은 이어진 출력의 값이고, 이어지지 않은 입력은 값이 없다.
    CHECK(HasValueLine(scene.Describe(GainNode, "In", nodegraph::PinDirection::Input)));
    CHECK(Shows(scene.Describe(GainNode, "Gain", nodegraph::PinDirection::Input), "Gain (Float)"));
    CHECK(scene.ClipSignal() > 0.0f);
    // 프레임이 오래 멈춘 뒤에도 띠가 이어진다.
    scene.Run(1, 10.0);
    CHECK(scene.ClipSignal() > 0.0f);

    // 편집으로 그래프를 바꿔도 값과 띠가 끊기지 않는다.
    REQUIRE(scene.SetGain(0.5f));
    bool kept = true;
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        scene.Run(1);
        kept = kept && scene.ClipSignal() > 0.0f &&
               HasValueLine(scene.DescribeOutput(GainNode, "Out"));
    }

    CHECK(kept && scene.Replacements() == 1);
    scene.Player().Stop();
    scene.Run(1);
    CHECK(Shows(scene.DescribeOutput(GainNode, "Out"), "Out (Audio)"));
    CHECK(scene.ClipSignal() == 0.0f);
}

// 되풀이하는 Trigger의 누계는 편집으로 감시 묶음이 바뀌어도 이어지고, 연결선은 울릴 때만 굵다.
TEST(EditorAudio_SoundGraphTriggerValues) {
    ValueScene scene("sound-graph-trigger-values", "sound-graph-trigger-values-engine");
    REQUIRE(scene.Open());
    const Guid repeat{SoundNodeHigh, 5};
    nodegraph::GraphCommandList add(scene.allocator);
    nodegraph::GraphNode node(scene.allocator);
    node.id = repeat;
    node.type = scene.preview.sounds.Intern("Sound.TriggerRepeat");
    node.typeSchemaVersion = soundgraph::SoundDocumentNodeVersion;
    nodegraph::NodeLayout layout(scene.allocator);
    layout.position = {260.0f, 300.0f};
    nodegraph::GraphEdge start;
    start.fromNode = Guid{SoundNodeHigh, 1};
    start.fromPin = scene.preview.sounds.Intern("On Play");
    start.toNode = repeat;
    start.toPin = scene.preview.sounds.Intern("Start");
    nodegraph::GraphEdge again;
    again.fromNode = repeat;
    again.fromPin = scene.preview.sounds.Intern("Repeat Out");
    again.toNode = PlayerNode;
    again.toPin = scene.preview.sounds.Intern("Play");
    soundgraph::SoundPinValue period(scene.preview.sounds.ObjectAllocator());
    // 띠에 보이는 시간보다 길어, 울린 뒤 띠가 비는 때가 있다.
    period.timeValue = 1.0;
    REQUIRE(add.AddNode(SoundMainGraph, node, layout) && add.Connect(SoundMainGraph, start) &&
            add.Connect(SoundMainGraph, again) && scene.SetValue(add, repeat, "Period", period) &&
            scene.Edit(add));
    scene.Run(2);
    scene.Canvas().FitAll();
    scene.Run(2);
    REQUIRE(scene.Play());
    const auto signal = [&]() noexcept {
        return scene.Signal(repeat, "Repeat Out", PlayerNode, "Play");
    };
    const auto runWhile = [&](bool loud) noexcept {
        for (uint32 frame = 0; frame < TriggerFrameLimit; ++frame) {
            if ((signal() > 0.0f) != loud) {
                return true;
            }

            scene.Run(1);
        }

        return false;
    };
    // 두 번 울린 뒤 조용해질 때까지 간다.
    REQUIRE(runWhile(false) && runWhile(true) && runWhile(false) && runWhile(true));
    const Text before = scene.DescribeOutput(repeat, "Repeat Out");
    const uint32 times = TriggeredTimes(before);
    REQUIRE(times > 0 && times < TriggerCountLimit);

    REQUIRE(scene.SetGain(0.5f));
    bool quiet = true;
    for (uint32 frame = 0; frame < TriggerQuietFrames; ++frame) {
        scene.Run(1);
        quiet = quiet && signal() == 0.0f;
    }

    CHECK(quiet && scene.Replacements() == 1);
    CHECK(scene.DescribeOutput(repeat, "Repeat Out").IsIdentical(before));
    // 다음 울림은 앞 누계에 더한다.
    REQUIRE(runWhile(false));
    CHECK(TriggeredTimes(scene.DescribeOutput(repeat, "Repeat Out")) == times + 1);
}

// 재생이 일시정지면 앞 값과 크기를 유지한다. 읽지 못하는 편집 뒤에도 그렇다.
TEST(EditorAudio_SoundGraphPinValuesHold) {
    ValueScene scene("sound-graph-values-hold", "sound-graph-values-hold-engine");
    REQUIRE(scene.Open() && scene.Play());
    scene.Run(SettleFrames * 4);
    REQUIRE(scene.ClipSignal() > 0.0f);
    REQUIRE(scene.SetClip(MissingId));
    bool kept = true;
    for (uint32 frame = 0; frame < SettleFrames * 4; ++frame) {
        scene.Run(1);
        kept = kept && scene.ClipSignal() > 0.0f &&
               HasValueLine(scene.DescribeOutput(GainNode, "Out"));
    }

    CHECK(kept && scene.Replacements() == 0);

    REQUIRE(scene.Player().Audio()->SetPlaybackPaused(scene.Player().Handle(), true));
    // 남은 최대까지 보인 뒤다(SoundPinPeakInterval보다 길게).
    scene.Run(SettleFrames * 3);
    const Text paused = scene.DescribeOutput(GainNode, "Out");
    scene.Run(SettleFrames * 4);
    CHECK(scene.ClipSignal() > 0.0f);
    CHECK(HasValueLine(paused));
    CHECK(scene.DescribeOutput(GainNode, "Out").IsIdentical(paused));
}

// 재생 중인 Clip 핀의 값은 에셋 이름이다.
TEST(EditorAudio_SoundGraphClipPinName) {
    ValueScene scene("sound-graph-clip-pin", "sound-graph-clip-pin-engine");
    REQUIRE(scene.Open());
    const Guid constant{SoundNodeHigh, 5};
    nodegraph::GraphCommandList add(scene.allocator);
    soundgraph::SoundConstantProperties clip(scene.preview.sounds.ObjectAllocator());
    clip.clipAsset = FixedId(RampId).value;
    nodegraph::GraphNode node(scene.allocator);
    node.id = constant;
    node.type = scene.preview.sounds.Intern("Sound.Constant.Clip");
    node.typeSchemaVersion = soundgraph::SoundDocumentNodeVersion;
    REQUIRE(node.properties.bytes.TryAppend(scene.preview.sounds.Record(clip).View()));
    nodegraph::NodeLayout layout(scene.allocator);
    layout.position = {260.0f, 300.0f};
    nodegraph::GraphEdge edge;
    edge.fromNode = constant;
    edge.fromPin = scene.preview.sounds.Intern("Value");
    edge.toNode = PlayerNode;
    edge.toPin = scene.preview.sounds.Intern("Clip");
    REQUIRE(add.AddNode(SoundMainGraph, node, layout) && add.Connect(SoundMainGraph, edge) &&
            scene.Edit(add));
    scene.Run(2);
    scene.Canvas().FitAll();
    scene.Run(2);
    REQUIRE(scene.Play());
    scene.Run(SettleFrames);
    CHECK(Shows(scene.DescribeOutput(constant, "Value"), "Value (Clip)\nRamp"));
}

// 토글을 끄면 연결선은 평소 모양이고 포인터가 있는 핀의 값만 본다.
TEST(EditorAudio_SoundGraphAnimateWires) {
    ValueScene scene("sound-graph-animate-wires", "sound-graph-animate-wires-engine");
    REQUIRE(scene.Open() && scene.Play());
    scene.Run(SettleFrames * 4);
    REQUIRE(scene.ClipSignal() > 0.0f && scene.ToggleWires());
    scene.Run(2);
    CHECK(scene.ClipSignal() == 0.0f);
    CHECK(!HasValueLine(scene.DescribeOutput(GainNode, "Out")));

    REQUIRE(scene.HoverOutput(GainNode));
    scene.Run(SettleFrames);
    CHECK(HasValueLine(scene.DescribeOutput(GainNode, "Out")));
    CHECK(!HasValueLine(scene.DescribeOutput(PlayerNode, "Out 0")));
    CHECK(scene.Canvas().HasToolTip());

    REQUIRE(scene.ToggleWires());
    scene.Run(SettleFrames);
    CHECK(scene.ClipSignal() > 0.0f);
    CHECK(HasValueLine(scene.DescribeOutput(PlayerNode, "Out 0")));

    // 연결선이 모두 화면 밖이면 포인터가 있는 핀 말고는 보지 않는다.
    editor::GraphViewTransform away = scene.Canvas().View();
    away.viewOffset = Vec2{100000.0f, 100000.0f};
    scene.Canvas().SetView(away);
    scene.Run(2);
    CHECK(!HasValueLine(scene.DescribeOutput(PlayerNode, "Out 0")));
    scene.Canvas().FitAll();
    scene.Run(SettleFrames);
    REQUIRE(scene.HoverOutput(GainNode));
    scene.Run(1);
    REQUIRE(scene.Canvas().HasToolTip() && scene.ClipSignal() > 0.0f);

    // 창을 놓으면 캔버스의 처리기도 떨어진다.
    const SharedPtr<ui::Element> kept = scene.content.element;
    const editor::GraphCanvas& canvas = scene.Canvas();
    Array<nodegraph::GraphEdge> visible(scene.allocator);
    REQUIRE(canvas.CollectVisibleWires(visible) && !visible.IsEmpty());
    const nodegraph::GraphEdge wire = visible[0];
    scene.content.release.Execute();
    scene.content.release = {};
    CHECK(scene.Paint());
    CHECK(!canvas.HasToolTip() && canvas.PaintedWireSignal(wire) == 0.0f);
}

// Patch 창은 재생하지 않으므로 이름과 타입만 보인다.
TEST(EditorAudio_SoundGraphPatchPins) {
    ValueScene scene("sound-graph-patch-pins", "sound-graph-patch-pins-engine");
    REQUIRE(scene.ready && scene.Register() && scene.preview.sounds.MakeGraph());
    REQUIRE(scene.OpenWindow(FixedId(PatchId), ObjectTypeIdOf<SoundGraphPatch>()));
    scene.Run(2);
    // Patch 문서의 2번 노드가 Gain이다.
    CHECK(Shows(scene.DescribeOutput(Guid{SoundNodeHigh, 2}, "Out"), "Out (Audio)"));
}

// 설정 문맥이 있으면 사용자 층에 쓰고 파일로 저장한다. 없으면 자기 값이다.
TEST(EditorAudio_SoundGraphEditorPreferences) {
    editor::SoundGraphEditorPreferences own;
    CHECK(own.AnimatesWires());
    own.SetAnimatesWires(false);
    CHECK(!own.AnimatesWires());

    SystemAllocator allocator;
    PreferencesConfig fixture(allocator);
    editor::ShellExtensions extensions(allocator);
    extensions.AttachEngineContext({.settings = fixture.config.Get()});
    editor::SoundGraphEditorPreferences preferences;
    preferences.Attach(extensions);
    CHECK(preferences.AnimatesWires());
    preferences.SetAnimatesWires(false);
    CHECK(!preferences.AnimatesWires());
    CHECK(!fixture.config->Get<editor::SoundGraphEditorUserSettings>().animateWires);
    StringBuilder<> path(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(path.TryAppendFormat("{}/{}/Config/Editor.json", fixture.root.View(), PinProjectName));
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), path.View(), uint64{1} << 20, bytes,
                          existed));
    CHECK(existed && StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                         .Contains("\"animateWires\""));
    // 바깥에서 바꾼 값(설정 화면)도 보인다.
    REQUIRE(config::SetUserValue(*fixture.config, "Editor.SoundGraphEditor.animateWires", "true"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.AnimatesWires());
    preferences.Detach();
}

} // namespace sound_graph_pin_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
