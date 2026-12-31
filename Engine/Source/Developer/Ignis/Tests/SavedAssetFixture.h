#pragma once

#include "IgnisExtractFixture.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ignis_extract_test {

// 에셋을 파일로 저장해 닫아 둘 수 있는 추출 환경이다. 파일은 메모리에 있다. 다른 에셋이 가리키는
// 에셋은 열린 채로 닫을 수 없으므로, 사라지는 것을 보려면 저장하고 닫은 뒤 파일을 지운다.
struct SavedAssetFixture {
    explicit SavedAssetFixture(const char* tag) noexcept
        : root(tag), fixture(&root), removed(fixture.env.allocator) {
        ready = root.made && fixture.ready && lock.Acquire(fixture.project.layout, 0).IsOk();
    }

    // assets를 저장하고 닫는다. 가리키는 것이 가리켜지는 것보다 앞에 온다.
    bool Store(Span<const AssetId> assets) noexcept {
        for (usize index = assets.Size(); index > 0; --index) {
            if (!fixture.set.Save(assets[index - 1], lock, EditorSaveOptions{})) {
                return false;
            }
        }

        for (const AssetId asset : assets) {
            if (!fixture.set.Close(asset)) {
                return false;
            }
        }

        return true;
    }

    // 이름이 fileName으로 끝나는 파일을 다른 프로그램이 쥔 것처럼 한다. 비면 놓는다.
    void Hold(const char* fileName) noexcept {
        MemoryFaults& faults = fixture.project.files.faults;
        faults.openRead = fileName != nullptr ? MemoryBusy : platform::FileStatus{};
        faults.readSuffix = fileName;
    }

    // 닫아 둔 에셋의 파일을 지운다. name은 /Game/Ignis/ 아래의 이름이다.
    bool RemoveFile(StringView name) noexcept {
        auto path = TryFormat(fixture.env.allocator, "Ignis/{}.rasset", name);
        if (!path || !fixture.project.files.Has(path.Value().View())) {
            return false;
        }

        removed.Clear();
        if (!removed.TryAppend(fixture.project.files.Bytes(path.Value().View()))) {
            return false;
        }

        fixture.project.files.Remove(path.Value().View());
        return Rebuild();
    }

    // 닫아 둔 에셋의 파일 가운데를 망가뜨린다. 머리는 남아 색인에 그대로 있다.
    bool DamageFile(StringView name) noexcept {
        if (!RemoveFile(name)) {
            return false;
        }

        Array<uint8> damaged(fixture.env.allocator);
        auto path = TryFormat(fixture.env.allocator, "Ignis/{}.rasset", name);
        if (!path || !damaged.TryAppend(removed.View())) {
            return false;
        }

        for (usize index = damaged.Size() / 2; index < damaged.Size(); ++index) {
            damaged[index] = static_cast<uint8>(~damaged[index]);
        }

        return fixture.project.files.AddFile(path.Value().View(), damaged.View()) && Rebuild();
    }

    // 마지막에 지운 파일을 되돌린다.
    bool RestoreFile(StringView name) noexcept {
        auto path = TryFormat(fixture.env.allocator, "Ignis/{}.rasset", name);
        return path && fixture.project.files.AddFile(path.Value().View(), removed.View()) &&
               Rebuild();
    }

    bool Rebuild() noexcept {
        PackageReadOptions options;
        options.engineVersion = TestEngineVersion;
        return fixture.project.index.Rebuild(fixture.project.files, options).IsOk();
    }

    TempProject root;
    Fixture fixture;
    AssetDatabaseLock lock;
    Array<uint8> removed;
    bool ready = false;
};

} // namespace rocks::ignis_extract_test
