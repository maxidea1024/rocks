#pragma once

#include <Core/CancelToken.h>
#include <Core/Math/Float16.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Preview/BakePreviewFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisRunner/BakePreviewLink.h>

#include "BakeRunFolder.h"

namespace rocks::ignis::test {

// 미리보기를 보는 쪽이다. 사건마다 파일을 읽어 검사하고, 받은 것을 적고, 파일을 지운다. RunBake를
// 부른 스레드에서만 불리므로 잠금이 없다.
class BakePreviewViewer final : public BakePreviewLink {
public:
    // 받은 tile 하나다.
    struct Seen {
        BakePreviewTile tile;
        uint32 file = 0;
        // 초벌이 끝나기 전에 왔는지다.
        bool isDraft = false;
    };

    BakePreviewViewer(BakeRunFolder& folder, const BakeScene& scene, Allocator& allocator) noexcept
        : tiles(allocator), events(allocator), volumeBricks(allocator), priority(allocator),
          folder_(folder), scene_(scene), allocator_(allocator) {
        auto revision = BakeSceneRevision(scene);
        CHECK(revision);
        revision_ = revision ? revision.Value() : ContentHash{};
    }

    void Notify(const BakePreviewEvent& event) noexcept override {
        CHECK(events.TryPushBack(event));
        switch (event.kind) {
        case BakePreviewEventKind::Tiles:
            ReadTiles(event.number);
            return;
        case BakePreviewEventKind::Volume:
            ReadVolume(event.number);
            return;
        case BakePreviewEventKind::Initial:
            CHECK(event.number == volumeCount);
            isDraftDone = true;
            return;
        case BakePreviewEventKind::Stopped:
            isStopped = true;
            return;
        }
    }

    bool TakePriority(Array<uint32>& allocations) noexcept override {
        ++priorityReads;
        if (shufflesPriority) {
            // 부를 때마다 다른 순서다.
            allocations.Clear();
            const auto count = static_cast<uint32>(scene_.allocations.Size());
            for (uint32 index = 0; index < count; ++index) {
                CHECK(allocations.TryPushBack((priorityReads * 7 + count - index) % count));
            }

            return true;
        }

        if (priorityReads != priorityAtRead) {
            return false;
        }

        allocations.Clear();
        CHECK(allocations.TryAppend(priority.View()));
        priorityFromFile = lastFile + 1;
        return true;
    }

    // 초벌에서 온 모든 단위의 tile이 저마다 하나인지다.
    bool DraftCovers(Span<const BakeWorkUnit> units) const noexcept {
        usize count = 0;
        usize drafts = 0;
        for (const Seen& seen : tiles) {
            drafts += seen.isDraft ? 1 : 0;
        }

        for (const BakeWorkUnit& unit : units) {
            if (unit.kind != BakeWorkUnitKind::Lightmap) {
                continue;
            }

            ++count;
            const Seen* seen = Find(unit, true);
            if (seen == nullptr) {
                return false;
            }
        }

        return drafts == count;
    }

    // 단위의 tile 가운데 마지막에 온 것이다.
    const Seen* Find(const BakeWorkUnit& unit, bool isDraft) const noexcept {
        for (usize index = tiles.Size(); index > 0; --index) {
            const Seen& seen = tiles[index - 1];
            if (seen.isDraft == isDraft && seen.tile.allocation == unit.allocation &&
                seen.tile.rect == unit.rect) {
                return &seen;
            }
        }

        return nullptr;
    }

    // 표본 수가 samples인 tile의 수다.
    usize CountOf(uint32 samples) const noexcept {
        usize count = 0;
        for (const Seen& seen : tiles) {
            count += seen.tile.sampleCount == samples ? 1 : 0;
        }

        return count;
    }

    // 받은 것이다.
    Array<Seen> tiles;
    Array<BakePreviewEvent> events;
    uint32 volumeCount = 0;
    // 볼륨 파일마다의 벽돌 수다.
    Array<usize> volumeBricks;
    uint32 lastFile = 0;
    bool isDraftDone = false;
    bool isStopped = false;
    // 마지막 볼륨 파일의 해시다.
    ContentHash volumeHash;

    // 시험이 정하는 것이다. 읽은 파일을 지우는지, 부를 때마다 순서를 바꾸는지다.
    bool deletesFiles = true;
    bool shufflesPriority = false;
    // priorityAtRead번째(1부터) TakePriority가 priority를 준다.
    uint32 priorityAtRead = 0;
    Array<uint32> priority;
    uint32 priorityReads = 0;
    // cancelAtFile번 파일을 받으면 cancel에 취소를 요청한다.
    uint32 cancelAtFile = 0;
    CancelSource* cancel = nullptr;
    // 목록을 준 뒤에 온 첫 파일의 번호다.
    uint32 priorityFromFile = 0;

private:
    // 사건의 파일을 읽는다. 번호는 하나씩 는다.
    bool ReadFile(uint32 number, StringView extension, Array<uint8>& bytes) noexcept {
        CHECK(!isStopped);
        CHECK(number > lastFile);
        lastFile = number;
        if (number == cancelAtFile) {
            (void)cancel->Cancel();
        }

        auto name = TryFormat(allocator_, "preview/{:08x}{}", number, extension);
        const bool isRead = name && folder_.Read(name.Value().View(), bytes);
        CHECK(isRead);
        if (isRead && deletesFiles) {
            CHECK(folder_.Remove(name.Value().View()));
        }

        return isRead;
    }

    void ReadTiles(uint32 number) noexcept {
        Array<uint8> bytes(allocator_);
        if (!ReadFile(number, ".tiles", bytes)) {
            return;
        }

        auto file =
            ReadBakePreviewFile(bytes.View(), revision_, scene_.allocations.View(), allocator_);
        CHECK(file);
        if (!file) {
            return;
        }

        CHECK(file.Value().number == number);
        for (BakePreviewTile& tile : file.Value().tiles) {
            CHECK(tiles.TryPushBack(
                Seen{static_cast<BakePreviewTile&&>(tile), number, !isDraftDone}));
        }
    }

    void ReadVolume(uint32 number) noexcept {
        constexpr uint32 AnyBricks = 100000;
        Array<uint8> bytes(allocator_);
        if (!ReadFile(number, ".volume", bytes)) {
            return;
        }

        auto file = ReadBakedVolumeFile(bytes.View(), AnyBricks, allocator_);
        CHECK(file);
        ++volumeCount;
        CHECK(volumeBricks.TryPushBack(file ? file.Value().baked.bricks.Size() : usize{0}));
        volumeHash = file ? file.Value().hash : ContentHash{};
    }

    BakeRunFolder& folder_;
    const BakeScene& scene_;
    Allocator& allocator_;
    ContentHash revision_;
};

} // namespace rocks::ignis::test
