#pragma once

#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphCommand.h>

// 재생 중인 SoundGraph 창의 시험 장면이다(Docs/Design/AudioSystem 3.60b.3·3.60b.5절). 장치는 Null
// Manual이라 시간을 기다리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_graph_editor_test {

using engine_audio_test::PumpFrames;

inline constexpr uint64 RampId = 3620;
// 어디에도 없는 에셋이다.
inline constexpr uint64 MissingId = 3699;
inline constexpr StringView RampPath = "/Game/Sounds/Ramp";
inline constexpr Guid PlayerNode{SoundNodeHigh, 2};
inline constexpr Guid GainNode{SoundNodeHigh, 3};
inline constexpr Guid OutputNode{SoundNodeHigh, 4};
inline constexpr uint32 RampFrames = audio::DefaultMixSampleRate * 4;
inline constexpr float RampPeak = 0.5f;
// 이득 보간과 생성기 FIFO, 교체 페이드(20 ms)가 모두 지나는 프레임 수다.
inline constexpr uint32 SettleFrames = 12;

struct LiveScene : WindowScene {
    using WindowScene::WindowScene;

    // 0에서 RampPeak까지 오르는 모노 clip이다. 출력 크기가 재생 위치다.
    bool MakeRamp() noexcept {
        SoundScene& sounds = preview.sounds;
        return sounds.Make<SoundClip>(
            RampPath, RampId, [&](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
                Array<uint8> bytes(allocator);
                if (!bytes.TryResize(usize{RampFrames} * 2)) {
                    return false;
                }

                for (uint32 frame = 0; frame < RampFrames; ++frame) {
                    const auto sample = static_cast<int16>(static_cast<float>(frame) * RampPeak *
                                                           32767.0f / RampFrames);
                    bytes[usize{frame} * 2] = static_cast<uint8>(sample & 0xFF);
                    bytes[usize{frame} * 2 + 1] = static_cast<uint8>(sample >> 8);
                }

                auto bulk = sounds.Packages().StageBulk(FixedId(RampId), rocks::Move(bytes));
                if (!bulk) {
                    return false;
                }

                clip.source.format = SoundSourceStorage::Int16;
                clip.source.bulk = bulk.Value();
                clip.channelCount = 1;
                clip.sampleRate = audio::DefaultMixSampleRate;
                clip.frameCount = RampFrames;
                return true;
            });
    }

    // 1 OnPlay → 2 Clip Player(Ramp) → 3 Gain → 4 출력인 그래프를 만들어 연다.
    bool OpenRampGraph() noexcept {
        SoundScene& sounds = preview.sounds;
        soundgraph::SoundPinValue clip(sounds.ObjectAllocator());
        clip.clipAsset = FixedId(RampId).value;
        asset = FixedId(GraphId);
        const bool made =
            MakeRamp() &&
            sounds.Make<SoundGraph>(
                GraphPath, GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                    return sounds.Fill(graph.document, [&](nodegraph::Graph& main) noexcept {
                        return sounds.AddNode(main, 1, "Sound.OnPlay") &&
                               sounds.AddNode(main, 2, "Sound.ClipPlayer.Mono") &&
                               sounds.AddNode(main, 3, "Sound.Gain") &&
                               sounds.AddNode(main, 4, "Sound.Output.Mono") &&
                               sounds.AddEdge(main, 1, "On Play", 2, "Play") &&
                               sounds.AddEdge(main, 2, "Out 0", 3, "In") &&
                               sounds.AddEdge(main, 3, "Out", 4, "Out 0") &&
                               sounds.AddEdge(main, 2, "On Finished", 4, "On Finished") &&
                               sounds.SetDefault(main, 1, "Clip", clip);
                    });
                });
        return made && OpenWindow(asset, ObjectTypeIdOf<SoundGraph>());
    }

    editor::GraphViewModel& Model() noexcept {
        return *Canvas().Model();
    }

    editor::SoundPreviewPlayer& Player() noexcept {
        return preview.player;
    }

    bool SetValue(nodegraph::GraphCommandList& list, Guid node, StringView pin,
                  const soundgraph::SoundPinValue& value) noexcept {
        const Array<uint8> bytes = preview.sounds.Record(value);
        return list.SetInputDefault(SoundMainGraph, node, preview.sounds.Intern(pin), bytes.View())
            .IsOk();
    }

    bool GainList(nodegraph::GraphCommandList& list, float gain) noexcept {
        soundgraph::SoundPinValue value(preview.sounds.ObjectAllocator());
        value.floatValue = gain;
        return SetValue(list, GainNode, "Gain", value);
    }

    bool Edit(const nodegraph::GraphCommandList& list) noexcept {
        return Model().Execute(list, Text(Invariant("Edit"))).IsSuccess();
    }

    bool SetGain(float gain) noexcept {
        nodegraph::GraphCommandList list(allocator);
        return GainList(list, gain) && Edit(list);
    }

    bool SetClip(uint64 id) noexcept {
        nodegraph::GraphCommandList list(allocator);
        soundgraph::SoundPinValue value(preview.sounds.ObjectAllocator());
        value.clipAsset = FixedId(id).value;
        return SetValue(list, PlayerNode, "Clip", value) && Edit(list);
    }

    bool Play() noexcept {
        return content.commands->Execute(editor::SoundGraphEditorPlayCommand) &&
               Player().IsPlaying(asset);
    }

    // 셸 프레임이다: 재생기, 편집기, 장치 순서다.
    void Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            preview.Frame();
            registration.Tick();
        }
    }

    // 다음 프레임이 내는 왼쪽 채널의 최대다.
    float Level() noexcept {
        Array<float> buffer(allocator);
        if (!buffer.TryResize(usize{PumpFrames} * 2)) {
            return -1.0f;
        }

        AudioEngineSubsystem* audio = Player().Audio();
        audio->Device()->NullOutput()->CaptureTo(Span<float>(buffer.Data(), buffer.Size()));
        Frames(1);
        return engine_audio_test::PeakOf(Span<const float>(buffer.Data(), buffer.Size())).left;
    }

    uint64 Replacements() noexcept {
        return Player().Audio()->ControlStats().graphReplacements;
    }
};

} // namespace rocks::sound_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
