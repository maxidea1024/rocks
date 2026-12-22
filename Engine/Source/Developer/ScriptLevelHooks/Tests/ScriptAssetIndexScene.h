#pragma once

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

// 저작 색인 장면이다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md 38.4절): 메모리 프로젝트의
// Content에 빈 에셋 패키지를 두고 색인한다.
namespace rocks::test::script_level_hooks {

struct AssetIndexScene {
    explicit AssetIndexScene(Allocator& allocator) noexcept : project(allocator) {
    }

    // Content 아래 file(`P1.rasset`)에 대표 에셋 T의 패키지를 쓴다. 한 env에서 id는 한 번만 쓴다.
    template <class T>
    bool Add(asset_test::AssetEnv& env, StringView file, uint64 id) noexcept {
        RootRef<Package> package;
        if (editor_set_test::MakeAsset<T>(*env.source, id, package).IsNull()) {
            return false;
        }

        const Array<uint8> bytes = asset_test::Write(env.allocator, *env.source, package.Handle(),
                                                     asset_test::EditorOptions());
        return !bytes.IsEmpty() && project.files.AddFile(file, bytes.View());
    }

    bool Rebuild() noexcept {
        return project.ready && project.files.Ready() && project.Rebuild();
    }

    const AssetIndex& Index() const noexcept {
        return project.index;
    }

    editor_set_test::Project project;
};

} // namespace rocks::test::script_level_hooks
