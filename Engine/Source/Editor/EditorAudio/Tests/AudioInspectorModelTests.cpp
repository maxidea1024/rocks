#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Inspector/AudioInspectorModel.h"
#include "../Private/Inspector/AudioInspectorText.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// Audio Inspector 테이블의 모델 시험이다(Docs/Design/AudioSystem 3.61.5절): 줄의 이어짐, 끝난 줄,
// 이벤트, 정렬과 거르기, 칸의 값. 엔진 없이 스냅숏을 지어낸다.
namespace audio_inspector_model_tests_file {

using namespace rocks;
using editor::AudioInspectorColumn;
using editor::AudioInspectorEventKind;
using editor::AudioInspectorModel;
using editor::AudioInspectorRow;

namespace {

constexpr double RetainSeconds = 2.0;

AssetId TestAsset(uint64 number) noexcept {
    return AssetId{Guid{.high = 0, .low = number}};
}

// 에셋은 "Sound<번호>", 주인은 "Actor<자리>"다. 부른 수를 센다.
class TestNames final : public editor::AudioInspectorNames {
public:
    explicit TestNames(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    void AssetName(AssetId asset, String& out) noexcept override {
        ++assets;
        Write("Sound{}", asset.value.low, out);
    }

    void OwnerNames(ObjectHandle component, String& actor, String& name) noexcept override {
        ++owners;
        Write("Actor{}", component.slot, actor);
        (void)name.TryAssign("Voice");
    }

    uint32 assets = 0;
    uint32 owners = 0;

private:
    template <class Value>
    void Write(StringView format, Value value, String& out) noexcept {
        StringBuilder<> text(allocator_);
        if (text.TryAppendFormat(format, value)) {
            (void)out.TryAssign(text.View());
        }
    }

    Allocator& allocator_;
};

AudioPlaybackSnapshot Playing(uint64 order,
                              PlaybackActivity activity = PlaybackActivity::Playing) noexcept {
    AudioPlaybackSnapshot playback;
    playback.order = order;
    playback.asset = TestAsset(order);
    playback.handle = {.slot = static_cast<uint32>(order), .generation = 1};
    playback.activity = activity;
    return playback;
}

AudioPlaybackEnd End(uint64 serial, uint64 order,
                     PlaybackEndReason reason = PlaybackEndReason::NaturalEnd) noexcept {
    AudioPlaybackEnd end;
    end.serial = serial;
    end.order = order;
    end.asset = TestAsset(order);
    end.reason = reason;
    return end;
}

struct ModelScene {
    ModelScene() noexcept : model(allocator), names(allocator) {
        model.SetRetainSeconds(RetainSeconds);
    }

    bool Update(std::initializer_list<AudioPlaybackSnapshot> playbacks,
                std::initializer_list<AudioPlaybackEnd> ends, double seconds) noexcept {
        return model
            .Update(Span<const AudioPlaybackSnapshot>(playbacks.begin(), playbacks.size()),
                    Span<const AudioPlaybackEnd>(ends.begin(), ends.size()), seconds, names)
            .IsOk();
    }

    // 보이는 줄의 순번이 이 차례인지다.
    bool Shows(std::initializer_list<uint64> orders) const noexcept {
        if (model.VisibleCount() != orders.size()) {
            return false;
        }

        usize at = 0;
        for (const uint64 order : orders) {
            if (model.VisibleRow(at++).Key() != order) {
                return false;
            }
        }

        return true;
    }

    // 이벤트의 종류가 이 차례인지다.
    bool Logged(std::initializer_list<AudioInspectorEventKind> kinds) const noexcept {
        if (model.Events().Size() != kinds.size()) {
            return false;
        }

        usize at = 0;
        for (const AudioInspectorEventKind kind : kinds) {
            if (model.Events()[at++].kind != kind) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    AudioInspectorModel model;
    TestNames names;
};

} // namespace

// 줄은 순번으로 이어지고 이름은 한 번만 찾는다. 처음 볼 때 이미 돌던 재생은 이벤트로 적지 않는다.
TEST(EditorAudio_AudioInspectorModelKeepsRows) {
    ModelScene scene;
    AudioPlaybackSnapshot first = Playing(1);
    first.component = {.registry = 1, .slot = 7, .generation = 1};
    REQUIRE(scene.Update({first, Playing(2)}, {}, 10.0));
    CHECK(scene.Shows({1, 2}) && scene.model.Events().IsEmpty());
    CHECK(scene.model.StartSeconds() == 10.0);
    CHECK(scene.names.assets == 2 && scene.names.owners == 1);
    const AudioInspectorRow* row = scene.model.Find(1);
    REQUIRE(row != nullptr);
    CHECK(row->name.View() == "Sound1" && row->actor.View() == "Actor7" &&
          row->component.View() == "Voice" && row->started && !row->ended);

    first.volume = 0.25f;
    REQUIRE(scene.Update({Playing(2), first, Playing(3)}, {}, 10.1));
    CHECK(scene.Shows({1, 2, 3}) && scene.names.assets == 3 && scene.names.owners == 1);
    CHECK(scene.model.Find(1)->playback.volume == 0.25f);
    CHECK(scene.Logged({AudioInspectorEventKind::Requested, AudioInspectorEventKind::Started}));
    CHECK(scene.model.Events()[0].order == 3 && scene.model.Events()[0].name.View() == "Sound3");
}

// 끝난 줄은 까닭과 함께 남았다가 정한 시간 뒤 사라진다. 끝난 뒤 온 묵은 스냅숏은 되살리지 않는다.
TEST(EditorAudio_AudioInspectorModelEndsRows) {
    ModelScene scene;
    AudioPlaybackSnapshot loud = Playing(1);
    loud.peak = 0.5f;
    REQUIRE(scene.Update({loud, Playing(2), Playing(3)}, {}, 0.0));
    // 1은 끝을 받았고 3은 끝 없이 사라졌다(월드가 끝남).
    REQUIRE(scene.Update({loud, Playing(2)}, {End(1, 1, PlaybackEndReason::Stopped)}, 1.0));
    const AudioInspectorRow* stopped = scene.model.Find(1);
    const AudioInspectorRow* removed = scene.model.Find(3);
    REQUIRE(stopped != nullptr && removed != nullptr);
    CHECK(stopped->ended && stopped->reason == PlaybackEndReason::Stopped);
    CHECK(stopped->playback.peak == 0.0f);
    CHECK(removed->ended && removed->reason == PlaybackEndReason::None);
    CHECK(!scene.model.Find(2)->ended);

    REQUIRE(scene.Update({loud, Playing(2)}, {End(1, 1, PlaybackEndReason::Stopped)}, 2.9));
    CHECK(scene.model.Find(1) != nullptr && scene.model.Find(1)->ended);
    REQUIRE(scene.Update({Playing(2)}, {End(1, 1, PlaybackEndReason::Stopped)}, 3.0));
    CHECK(scene.Shows({2}) && scene.model.Find(1) == nullptr && scene.model.Find(3) == nullptr);
    // 줄이 자리를 옮겨도 키로 찾는다.
    CHECK(scene.model.Find(2) != nullptr && scene.model.Find(2)->Key() == 2);
    CHECK(scene.Logged({AudioInspectorEventKind::Ended, AudioInspectorEventKind::Ended}));
}

// 스냅숏 사이에서 시작하고 끝난 재생도 이벤트 둘과 끝난 줄로 남는다. 보기 전에 끝난 것은 넣지
// 않는다.
TEST(EditorAudio_AudioInspectorModelShortPlaybacks) {
    ModelScene scene;
    REQUIRE(scene.Update({}, {End(1, 1)}, 0.0));
    CHECK(scene.model.RowCount() == 0 && scene.model.Events().IsEmpty());
    REQUIRE(scene.Update({}, {End(1, 1), End(2, 2, PlaybackEndReason::VoiceLimit)}, 0.1));
    REQUIRE(scene.model.RowCount() == 1);
    CHECK(scene.model.VisibleRow(0).ended && scene.model.VisibleRow(0).name.View() == "Sound2");
    CHECK(scene.Logged({AudioInspectorEventKind::Requested, AudioInspectorEventKind::Ended}));
    CHECK(scene.model.Events()[1].reason == PlaybackEndReason::VoiceLimit);

    // 다시 보기 시작하면(ClearRows) 이벤트는 남고 줄만 비운다. Reset은 둘 다 비운다.
    scene.model.ClearRows();
    CHECK(scene.model.RowCount() == 0 && scene.model.Events().Size() == 2);
    REQUIRE(scene.Update({}, {End(1, 1), End(2, 2)}, 0.2));
    CHECK(scene.model.RowCount() == 0);
    scene.model.Reset();
    CHECK(scene.model.Events().IsEmpty());
}

// 상태가 바뀔 때마다 이벤트 하나다. 일시정지는 상태와 따로다.
TEST(EditorAudio_AudioInspectorModelLogsChanges) {
    ModelScene scene;
    REQUIRE(scene.Update({}, {}, 0.0));
    REQUIRE(scene.Update({Playing(1, PlaybackActivity::Waiting)}, {}, 0.1));
    REQUIRE(scene.Update({Playing(1)}, {}, 0.2));
    REQUIRE(scene.Update({Playing(1)}, {}, 0.3));
    REQUIRE(scene.Update({Playing(1, PlaybackActivity::Virtual)}, {}, 0.4));
    REQUIRE(scene.Update({Playing(1)}, {}, 0.5));
    REQUIRE(scene.Update({Playing(1, PlaybackActivity::Voiceless)}, {}, 0.6));
    AudioPlaybackSnapshot paused = Playing(1);
    paused.paused = true;
    REQUIRE(scene.Update({paused}, {}, 0.7));
    REQUIRE(scene.Update({Playing(1, PlaybackActivity::Stopping)}, {}, 0.8));
    REQUIRE(scene.Update({}, {End(1, 1, PlaybackEndReason::Stopped)}, 0.9));
    CHECK(scene.Logged({AudioInspectorEventKind::Requested, AudioInspectorEventKind::Started,
                        AudioInspectorEventKind::Virtualized, AudioInspectorEventKind::Resumed,
                        AudioInspectorEventKind::VoiceLost, AudioInspectorEventKind::Resumed,
                        AudioInspectorEventKind::Paused, AudioInspectorEventKind::Stopping,
                        AudioInspectorEventKind::Unpaused, AudioInspectorEventKind::Ended}));
    const uint64 last = scene.model.Events()[9].serial;
    CHECK(last == scene.model.Events()[0].serial + 9 && scene.model.Events()[9].time == 0.9);

    // 비워도 번호는 이어진다.
    scene.model.ClearEvents();
    REQUIRE(scene.Update({Playing(2)}, {}, 1.0));
    REQUIRE(!scene.model.Events().IsEmpty());
    CHECK(scene.model.Events()[0].serial == last + 1);
}

// 이벤트가 상한에 차면 오래된 절반을 버리고 번호는 이어진다.
TEST(EditorAudio_AudioInspectorModelLimitsEvents) {
    ModelScene scene;
    scene.model.SetRetainSeconds(0.0);
    REQUIRE(scene.Update({}, {}, 0.0));
    // 재생마다 이벤트 둘이다.
    constexpr uint64 Count = AudioInspectorModel::MaxEvents / 2;
    for (uint64 order = 1; order <= Count; ++order) {
        REQUIRE(scene.Update({}, {End(order, order)}, 0.0));
    }

    CHECK(scene.model.Events().Size() == AudioInspectorModel::MaxEvents);
    CHECK(scene.model.RowCount() == 0);
    REQUIRE(scene.Update({}, {End(Count + 1, Count + 1)}, 0.0));
    const Span<const editor::AudioInspectorEvent> events = scene.model.Events();
    REQUIRE(events.Size() == AudioInspectorModel::MaxEvents / 2 + 2);
    CHECK(events[events.Size() - 1].order == Count + 1);
    CHECK(events[events.Size() - 1].serial - events[0].serial == events.Size() - 1);
}

// 글자 열은 대소문자를 가리지 않고, 값이 같으면 재생한 차례다. 정렬은 다음 고침에도 남는다.
TEST(EditorAudio_AudioInspectorModelSorts) {
    ModelScene scene;
    AudioPlaybackSnapshot playbacks[] = {Playing(1), Playing(2), Playing(3)};
    playbacks[0].volume = 0.5f;
    playbacks[1].volume = 1.0f;
    playbacks[2].volume = 0.5f;
    REQUIRE(scene.Update({playbacks[0], playbacks[1], playbacks[2]}, {}, 0.0));
    scene.model.SetSort(AudioInspectorColumn::Volume, true);
    CHECK(scene.Shows({2, 1, 3}));
    scene.model.SetSort(AudioInspectorColumn::Volume, false);
    CHECK(scene.Shows({1, 3, 2}));
    scene.model.SetSort(AudioInspectorColumn::Name, true);
    CHECK(scene.Shows({3, 2, 1}));
    REQUIRE(scene.Update({playbacks[0], playbacks[1], playbacks[2], Playing(4)}, {}, 0.1));
    CHECK(scene.Shows({4, 3, 2, 1}));
}

// 글자와 상태로 거른다. 끝난 줄은 상태 하나로 센다.
TEST(EditorAudio_AudioInspectorModelFilters) {
    ModelScene scene;
    AudioPlaybackSnapshot owned = Playing(2, PlaybackActivity::Virtual);
    owned.component = {.registry = 1, .slot = 9, .generation = 1};
    REQUIRE(scene.Update({Playing(1), owned, Playing(3)}, {}, 0.0));
    REQUIRE(scene.Update({Playing(1), owned}, {End(1, 3)}, 0.1));
    REQUIRE(scene.model.SetFilter("actor9"));
    CHECK(scene.Shows({2}));
    REQUIRE(scene.model.SetFilter("sound"));
    CHECK(scene.Shows({1, 2, 3}));
    REQUIRE(scene.model.SetFilter(""));

    scene.model.SetStates(editor::AudioInspectorStateBit(PlaybackActivity::Virtual));
    CHECK(scene.Shows({2}));
    scene.model.SetStates(editor::AudioInspectorEndedState);
    CHECK(scene.Shows({3}));
    scene.model.SetStates(editor::AudioInspectorAllStates & ~editor::AudioInspectorEndedState);
    CHECK(scene.Shows({1, 2}) && scene.model.RowCount() == 3);
}

// 칸의 값: 자리 없는 소리의 거리와 감쇠는 비고, 크기는 dB나 선형이며, 소리가 없으면 -inf다.
TEST(EditorAudio_AudioInspectorCellValues) {
    SystemAllocator allocator;
    AudioInspectorRow row(allocator);
    row.playback = Playing(12);
    row.playback.volume = 0.5f;
    row.playback.pitch = 1.25f;
    const auto text = [&](AudioInspectorColumn column, bool decibels,
                          StringView expected) noexcept {
        const Optional<int64> value = editor::AudioInspectorCellValue(row, column, decibels);
        if (!value) {
            return false;
        }

        SourceTextContextProvider source;
        const auto shown =
            ResolveText(editor::AudioInspectorCellText(column, *value, decibels), source.Acquire());
        return shown && shown.Value().value.View() == expected;
    };
    CHECK(!editor::AudioInspectorCellValue(row, AudioInspectorColumn::Distance, true));
    CHECK(!editor::AudioInspectorCellValue(row, AudioInspectorColumn::DistanceAttenuation, true));
    CHECK(!editor::AudioInspectorCellValue(row, AudioInspectorColumn::Name, true));
    CHECK(text(AudioInspectorColumn::PlayOrder, true, "12"));
    CHECK(text(AudioInspectorColumn::Volume, false, "0.5"));
    CHECK(text(AudioInspectorColumn::Volume, true, "-6 dB"));
    CHECK(text(AudioInspectorColumn::Amplitude, true, "-inf dB"));
    CHECK(text(AudioInspectorColumn::Amplitude, false, "0"));
    CHECK(text(AudioInspectorColumn::Pitch, true, "1.25"));

    row.playback.positioned = true;
    row.playback.attenuated = true;
    row.playback.distance = 149.6f;
    CHECK(text(AudioInspectorColumn::Distance, true, "150"));
    CHECK(text(AudioInspectorColumn::DistanceAttenuation, false, "1"));
}

} // namespace audio_inspector_model_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
