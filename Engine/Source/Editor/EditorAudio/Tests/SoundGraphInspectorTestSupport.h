#pragma once

#include "../Private/SoundArrayElementCell.h"
#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Inspector/InspectorTargets.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>

// SoundGraph 창의 Details 탭에 진짜 Inspector를 붙이는 시험 재료다(Docs/Design/AudioSystem
// 3.60a.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_graph_editor_test {

// EditorBackend 모듈의 타입을 등록한다.
Result<void> RegisterEditorBackendTypes(ModuleRegistration& modules) noexcept;

// 편집기 모듈 타입의 등록이다. 끝날 때 뺀다.
struct EditorTypes {
    explicit EditorTypes(AssetEnv& env) noexcept : registration(env.types, env.allocator) {
    }

    ~EditorTypes() noexcept {
        CHECK(registration.Unregister().IsOk());
    }

    ModuleRegistration registration;
};

// scene의 창이 대역 대신 진짜 Inspector를 세부 내용으로 쓰게 한다. 만든 창 내용은 이 객체보다 먼저
// 놓는다(대리 객체의 타입 등록이 함께 빠진다).
//
// 사용 예:
//   EditorScene scene("window", "window-engine");
//   InspectorDetails inspector(scene);
//   REQUIRE(scene.ready && inspector.inspectorReady && scene.Register());
struct InspectorDetails {
    explicit InspectorDetails(EditorScene& scene) noexcept
        : types(scene.preview.sounds.env), editors(scene.allocator), scene_(scene) {
        inspectorReady = RegisterEditorBackendTypes(types.registration) &&
                         RegisterDefaultValueEditors(editors) &&
                         RegisterSoundArrayElementCell(editors);
        scene.detailsFactory = editor::AssetDetailsFactory::CreateLambda(
            [this](const editor::AssetDetailsArgs& args) noexcept { return MakeInspector(args); });
    }

    ~InspectorDetails() noexcept {
        scene_.detailsFactory = {};
    }

    InspectorDetails(const InspectorDetails&) = delete;
    InspectorDetails& operator=(const InspectorDetails&) = delete;

    EditorTypes types;
    editor::InspectorValueEditors editors;
    // 마지막으로 만든 보기다.
    SharedPtr<editor::InspectorView> view;
    bool inspectorReady = false;

private:
    // Inspector 모듈의 세부 공장과 같다(설정 기억은 없다).
    Result<editor::AssetDetailsContent>
    MakeInspector(const editor::AssetDetailsArgs& args) noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<editor::InspectorView>::TryMake(scene_.allocator, scene_.allocator,
                                                              args.shaper, ui::Platform{});
        if (!made) {
            return Made::Failure(made.Error());
        }

        view = made.Value();
        if (auto built =
                view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
            !built) {
            return Made::Failure(built.Error());
        }

        view->SetAssetContext({.assets = args.assets, .browsing = args.browsing});
        const auto show = [shown = view, document = args.document, commands = args.commands,
                           object = args.object](
                              const editor::AssetDetailsTargets& targets) noexcept -> Result<void> {
            const ObjectHandle asset[] = {object};
            if (targets.document == nullptr) {
                return shown->SetTargets(
                    {.document = document, .commands = commands, .objects = asset});
            }

            return shown->SetTargets({.document = targets.document,
                                      .commands = targets.commands,
                                      .objects = targets.objects,
                                      .defaults = targets.defaults});
        };
        if (auto shown = show({}); !shown) {
            return Made::Failure(shown.Error());
        }

        ++scene_.detailsMade;
        editor::AssetDetailsContent built;
        built.element = view;
        built.release = Delegate<void()>::CreateLambda([this, shown = view]() noexcept {
            CHECK(shown->SetTargets({}).IsOk());
            ++scene_.detailsReleased;
        });
        built.retarget =
            Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(show);
        return Made::Success(Move(built));
    }

    EditorScene& scene_;
};

} // namespace rocks::sound_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
