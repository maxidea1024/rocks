#pragma once

#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test {

// 시험 하나가 쓰는 굽기 폴더다. 현재 폴더 아래에 만들고 끝나면 지운다.
//
//   <폴더>/scene.bin, <폴더>/out/...
class BakeRunFolder {
public:
    explicit BakeRunFolder(Allocator& allocator) noexcept
        : allocator_(&allocator), root_(allocator), scene_(allocator), out_(allocator) {
        auto guid = TryNewGuid();
        CHECK(guid);
        auto root = TryFormat(allocator, "ignis-run-{}", guid.Value());
        CHECK(root);
        root_ = static_cast<String&&>(root.Value());
        auto scene = TryFormat(allocator, "{}/{}", root_.View(), SceneName);
        auto out = TryFormat(allocator, "{}/out", root_.View());
        CHECK(scene);
        CHECK(out);
        scene_ = static_cast<String&&>(scene.Value());
        out_ = static_cast<String&&>(out.Value());
    }

    BakeRunFolder(const BakeRunFolder&) = delete;
    BakeRunFolder& operator=(const BakeRunFolder&) = delete;

    ~BakeRunFolder() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root_.View().Data(),
                                            root_.View().ByteCount());
    }

    bool WriteScene(const BakeScene& scene) noexcept {
        Array<uint8> bytes(*allocator_);
        return WriteBakeScene(scene, bytes) && Write(root_.View(), SceneName, bytes.View());
    }

    StringView ScenePath() const noexcept {
        return scene_.View();
    }

    StringView Out() const noexcept {
        return out_.View();
    }

    // out 아래 파일을 읽는다. 없으면 false다.
    bool Read(StringView name, Array<uint8>& bytes) const noexcept {
        auto path = TryFormat(*allocator_, "{}/{}", out_.View(), name);
        bool existed = false;
        constexpr uint64 MaxBytes = uint64{64} << 20;
        return path &&
               ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(), MaxBytes, bytes,
                             existed) &&
               existed;
    }

    bool Has(StringView name) const noexcept {
        Array<uint8> bytes(*allocator_);
        return Read(name, bytes);
    }

    // out 아래 파일을 쓴다. name에는 하위 폴더를 쓸 수 있다.
    bool WriteOut(StringView name, Span<const uint8> bytes) noexcept {
        return Write(out_.View(), name, bytes);
    }

    // out 아래 파일을 지운다.
    bool Remove(StringView name) noexcept {
        auto path = TryFormat(*allocator_, "{}/{}", out_.View(), name);
        return path && static_cast<bool>(platform::PhysicalFileSystem().Delete(
                           path.Value().View().Data(), path.Value().View().ByteCount()));
    }

    // out/units의 파일 수다.
    usize UnitFileCount() const noexcept {
        return FileCount("units");
    }

    // out/final의 할당 파일 수다. 볼륨 파일은 세지 않는다.
    usize AllocationFileCount() const noexcept {
        return FileCount("final", BakeAllocationFileExtension);
    }

    // 두 폴더의 결과(단위 파일·할당 파일·볼륨 파일·result.rigr)가 byte까지 같은지다.
    static bool SameResults(const BakeRunFolder& left, const BakeRunFolder& right,
                            uint32 unitCount) noexcept {
        if (!SameFile(left, right, "result.rigr")) {
            return false;
        }

        for (uint32 unit = 0; unit < unitCount; ++unit) {
            auto name = TryFormat(*left.allocator_, "units/{:08x}.rigu", unit);
            if (!name || !SameFile(left, right, name.Value().View())) {
                return false;
            }
        }

        constexpr StringView Volume = "final/volume.rigv";
        if (left.Has(Volume) != right.Has(Volume) ||
            (left.Has(Volume) && !SameFile(left, right, Volume))) {
            return false;
        }

        const usize allocationCount = left.AllocationFileCount();
        for (usize allocation = 0; allocation < allocationCount; ++allocation) {
            auto name = TryFormat(*left.allocator_, "final/{:08x}.rigl", allocation);
            if (!name || !SameFile(left, right, name.Value().View())) {
                return false;
            }
        }

        return left.UnitFileCount() == unitCount && right.UnitFileCount() == unitCount &&
               allocationCount > 0 && right.AllocationFileCount() == allocationCount;
    }

    static bool SameFile(const BakeRunFolder& left, const BakeRunFolder& right,
                         StringView name) noexcept {
        Array<uint8> a(*left.allocator_);
        Array<uint8> b(*left.allocator_);
        return left.Read(name, a) && right.Read(name, b) && a.Size() == b.Size() &&
               platform::MemoryCompare(a.Data(), b.Data(), a.Size()) == 0;
    }

private:
    static constexpr StringView SceneName = "scene.bin";

    usize FileCount(StringView folder, StringView suffix = {}) const noexcept {
        Array<String> paths(*allocator_);
        auto path = TryFormat(*allocator_, "{}/{}", out_.View(), folder);
        bool exists = false;
        CHECK(path);
        CHECK(ListDirectoryFiles(platform::PhysicalFileSystem(), path.Value().View(), suffix, paths,
                                 exists));
        return paths.Size();
    }

    bool Write(StringView directory, StringView name, Span<const uint8> bytes) noexcept {
        for (usize end = name.ByteCount(); end > 0; --end) {
            if (name.Data()[end - 1] == '/') {
                auto folder =
                    TryFormat(*allocator_, "{}/{}", directory, StringView(name.Data(), end - 1));
                return folder &&
                       Write(folder.Value().View(),
                             StringView(name.Data() + end, name.ByteCount() - end), bytes);
            }
        }

        return static_cast<bool>(WriteFileAtomically(platform::PhysicalFileSystem(), *allocator_,
                                                     directory, name, bytes));
    }

    Allocator* allocator_;
    String root_;
    String scene_;
    String out_;
};

} // namespace rocks::ignis::test
