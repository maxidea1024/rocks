#pragma once

#include "EditorAssetSessionTestSupport.h"

#include <cstdio>

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// Tryout 세션 시험 재료다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.8절,
// Docs/Design/ScriptRuntime/ 35-EI6f.ko.md 32.98절 c-D7 — 세션 시험과 셸 Sparks 반영 시험이 같이
// 쓴다): 편집 World와 레벨 본문, 시작 인자, 엔진 묶음 쥐기, 시험 Sparks 프로그램 목록 파일.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::tryout_session_test {

// 저장 fixture Actor 수다(EditorOnly Actor 하나는 따로 더한다).
inline constexpr uint32 SessionActors = 2;
// 시험 프레임 delta(초)다.
inline constexpr double SessionFrameSeconds = 1.0 / 60.0;
// 편집 World 문맥이다("TRYSES").
inline constexpr ContextId EditSceneContext{0x545259534553ull, 1};
// 시험 World 시간 단계의 프레임 delta 상한(초)·최대 하위 단계 수다.
inline constexpr double SessionMaxFrameSeconds = 0.25;
inline constexpr uint32 SessionMaxSubsteps = 8;

// 세션 Engine의 시험 타입 등록이다(world fixture 모듈 — TryoutStartArgs::registerModuleTypes).
Result<void> RegisterSessionFixtures(ModuleRegistration& modules) noexcept;

// 편집 World와 그 레벨 본문이다(편집기 타입 Registry — Tryout Engine과 다른 Registry): 저장 fixture
// Actor SessionActors개(component 하나씩)와 EditorOnly Actor 하나.
struct EditScene {
    explicit EditScene(asset_test::AssetEnv& env) noexcept;

    ~EditScene() {
        if (edit.Get() != nullptr) {
            CHECK(edit->Shutdown().IsOk());
        }
    }

    // body 사본이다(세션마다 하나씩 넘긴다).
    bool Copy(TryoutLevelBody& out) const noexcept {
        out.level = body.level;
        out.actorCount = body.actorCount;
        return out.bytes.TryAppend(body.bytes.View()).IsOk() &&
               out.types.TryAppend(body.types.View()).IsOk() &&
               out.subobjects.TryAppend(body.subobjects.View()).IsOk();
    }

    UniquePtr<World> edit;
    TryoutLevelBody body;
    bool ready = false;
};

inline editor::TryoutStartArgs SessionArgs(uint32 id) noexcept {
    editor::TryoutStartArgs args;
    args.modules = &test::ProcessModules();
    args.registerModuleTypes = &RegisterSessionFixtures;
    args.fixedFrameDeltaSeconds = SessionFrameSeconds;
    args.gcWorkers = 0;
    args.sessionId = id;
    args.mapName = "SessionMain";
    args.game.timeStep = {SessionFrameSeconds, SessionMaxFrameSeconds, SessionMaxSubsteps};
    return args;
}

// 엔진 묶음을 시험 동안 하나 쥔다(STD175 — 셸이 쥐는 것과 같다).
struct EngineGroupHold {
    EngineGroupHold() noexcept {
        held = test::ProcessModules().StartEngineGroup().IsOk();
    }

    ~EngineGroupHold() {
        if (held) {
            test::ProcessModules().ShutdownEngineGroup();
        }
    }

    bool held = false;
};

// 모듈 없는 Sparks 프로그램 목록이다(목록 읽기·Subsystem 연결만 본다 — 모듈 실행은 ScriptGame
// 시험).
inline constexpr StringView EmptySparksProgram = "{\"format\": 1, \"modules\": []}\n";
// 읽지 못하는 목록이다(형식 번호 없음).
inline constexpr StringView BrokenSparksProgram = "{\"modules\": []}\n";

// 시험 프로그램 목록 파일이다(현재 폴더 아래 `rocks-tryout-sparks-<tag>-<pid>/
// Program.sparkprogram.json` — 끝나면 지운다).
struct TryoutSparksProgram {
    TryoutSparksProgram(const char* tag, StringView content) noexcept {
        const int rootCount = snprintf(root, sizeof(root), "rocks-tryout-sparks-%s-%u", tag,
                                       static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = rootCount > 0 ? static_cast<usize>(rootCount) : 0;
        const int fileCount = snprintf(file, sizeof(file), "%s/Program.sparkprogram.json", root);
        fileBytes = fileCount > 0 ? static_cast<usize>(fileCount) : 0;
        platform::FileSystem& files = platform::PhysicalFileSystem();
        if (rootBytes == 0 || rootBytes >= sizeof(root) || fileBytes == 0 ||
            fileBytes >= sizeof(file) || !platform::MakeDirectoryTree(files, root, rootBytes)) {
            return;
        }

        made = true;
        platform::File list;
        written = list.Open(files, file, fileBytes, platform::FileOpenMode::CreateAlways) &&
                  list.WriteAll(content.Data(), content.ByteCount()).status && list.Close();
    }

    ~TryoutSparksProgram() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView File() const noexcept {
        return StringView(file, fileBytes);
    }

    char root[96] = {};
    usize rootBytes = 0;
    char file[160] = {};
    usize fileBytes = 0;
    bool made = false;
    bool written = false;
};

} // namespace rocks::tryout_session_test
#endif
