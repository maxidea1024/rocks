#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualShadowRedrawReference.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/Test.h>

// 그림자의 목록이 넘친 뒤 빠진 페이지를 모두 다시 그리는지 본다(Docs/Design/VirtualShadows 9.6절).
using namespace rocks;

namespace virtual_shadow_redraw_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

// 페이지마다 마지막으로 그린 프레임과, 그때 목록이 넘쳤는가를 갖는 풀이다.
class Pool {
public:
    Pool(Allocator& allocator, uint32 pages) noexcept
        : redraw(pages), drawn_(allocator), bad_(allocator) {
        ready_ = drawn_.TryResize(pages).IsOk() && bad_.TryResize(pages).IsOk();
    }

    bool IsReady() const noexcept {
        return ready_;
    }

    // 프레임을 시작하고 다시 그릴 페이지를 그린다. 그 수를 돌려준다.
    uint32 Begin(bool reset = false) noexcept {
        ++frame_;
        redraw.Plan(frame_, reset);
        uint32 count = 0;
        for (uint32 page = 0; page < drawn_.Size(); ++page) {
            if (reset || redraw.Redraws(page, drawn_[page])) {
                Draw(page);
                ++count;
            }
        }

        return count;
    }

    void Draw(uint32 page) noexcept {
        drawn_[page] = frame_;
        bad_[page] = false;
    }

    // 이 프레임의 목록이 넘쳤다. 이 프레임에 그린 페이지는 모두 틀렸다고 본다.
    void Overflow() noexcept {
        redraw.NoteOverflow();
        for (uint32 page = 0; page < drawn_.Size(); ++page) {
            bad_[page] = bad_[page] || drawn_[page] == frame_;
        }
    }

    uint32 BadPages() const noexcept {
        uint32 count = 0;
        for (const bool bad : bad_) {
            count += bad ? 1u : 0u;
        }

        return count;
    }

    uint32 Frame() const noexcept {
        return frame_;
    }

    VirtualShadowRedrawReference redraw;

private:
    Array<uint32> drawn_;
    Array<bool> bad_;
    uint32 frame_ = 0;
    bool ready_ = false;
};

} // namespace

// 넘친 적이 없으면 아무것도 버리지 않는다. 한 번 넘치면 그 프레임에 그린 것만 한 번 버리고 쉰다.
TEST(VirtualShadowRedraw_RedrawsOneOverflownFrame) {
    SystemAllocator allocator;
    Pool pool(allocator, 600);
    REQUIRE(pool.IsReady());
    CHECK(pool.Begin(true) == 600);
    CHECK(pool.Begin() == 0 && pool.redraw.IsIdle());
    for (uint32 page = 0; page < 600; page += 3) {
        pool.Draw(page);
    }

    pool.Overflow();
    CHECK(!pool.redraw.IsIdle() && pool.BadPages() == 200);
    // 창 셋(256, 256, 88)이 풀을 한 번 훑는다.
    CHECK(pool.Begin() == 86 && pool.redraw.Current().count == 256);
    CHECK(pool.Begin() == 85 && pool.redraw.Current().start == 256);
    CHECK(pool.Begin() == 29 && pool.redraw.Current().count == 88);
    CHECK(pool.BadPages() == 0);
    CHECK(pool.Begin() == 0 && pool.redraw.IsIdle());
    CHECK(pool.redraw.Current().cursor == 0);
}

// 다시 그리는 프레임에 또 넘치면 창을 줄이고, 넘치지 않으면 다시 늘린다.
TEST(VirtualShadowRedraw_ResizesTheWindow) {
    SystemAllocator allocator;
    Pool pool(allocator, 16384);
    REQUIRE(pool.IsReady());
    (void)pool.Begin(true);
    pool.Overflow();
    const uint32 shrinking[] = {256, 128, 64, 32, 16, 16, 16};
    for (const uint32 length : shrinking) {
        CHECK(pool.Begin() == length);
        CHECK(pool.redraw.Current().count == length);
        pool.Overflow();
    }

    // 줄어들기만 했으면 끝까지 다시 자란다. 목록이 자란 뒤에는 빨리 끝나야 한다.
    const uint32 growing[] = {16, 32, 64, 128, 256, 256};
    for (const uint32 length : growing) {
        CHECK(pool.Begin() == length);
    }

    // 늘린 창에서 넘치면 그 절반에 머문다.
    pool.Overflow();
    CHECK(pool.Begin() == 128);
    CHECK(pool.Begin() == 256);
    pool.Overflow();
    CHECK(pool.Begin() == 128);
    CHECK(pool.Begin() == 128);
    CHECK(pool.redraw.Current().ceiling == 128);
}

// 모두 버리면 앞의 일을 잊는다. 그 프레임에 넘친 것은 잊지 않는다.
TEST(VirtualShadowRedraw_ForgetsOnReset) {
    SystemAllocator allocator;
    Pool pool(allocator, 512);
    REQUIRE(pool.IsReady());
    (void)pool.Begin(true);
    pool.Overflow();
    CHECK(pool.Begin(true) == 512 && pool.redraw.IsIdle());
    CHECK(pool.Begin() == 0);
    (void)pool.Begin(true);
    pool.Overflow();
    CHECK(pool.Begin() == 256 && pool.Begin() == 256);
    CHECK(pool.Begin() == 0 && pool.redraw.IsIdle() && pool.BadPages() == 0);
}

// 한 프레임에 그릴 수 있는 페이지가 정해져 있어도, 창의 하한보다 많으면 끝난다.
TEST(VirtualShadowRedraw_FinishesWithASmallList) {
    SystemAllocator allocator;
    const uint32 limits[] = {16, 40, 100, 255};
    for (const uint32 limit : limits) {
        Pool pool(allocator, 4096);
        REQUIRE(pool.IsReady());
        (void)pool.Begin(true);
        pool.Overflow();
        uint32 frames = 0;
        while (!pool.redraw.IsIdle() && frames < 2000) {
            ++frames;
            if (pool.Begin() > limit) {
                pool.Overflow();
            }
        }

        CHECK(pool.redraw.IsIdle() && pool.BadPages() == 0);
    }
}

// 임의로 그리고 임의로 넘친다. 쉴 때는 틀린 페이지가 없고, 더 넘치지 않으면 두 바퀴 안에 쉰다.
TEST(VirtualShadowRedraw_RandomFramesLeaveNoBadPage) {
    SystemAllocator allocator;
    RandomStream random(311);
    uint32 idleFrames = 0;
    uint32 badSeen = 0;
    for (uint32 round = 0; round < 60; ++round) {
        const uint32 pages = 300 + random.NextUInt32Below(1500);
        Pool pool(allocator, pages);
        REQUIRE(pool.IsReady());
        (void)pool.Begin(true);
        const uint32 rare = 2 + random.NextUInt32Below(30);
        for (uint32 frame = 0; frame < 150; ++frame) {
            (void)pool.Begin(random.NextUInt32Below(200) == 0);
            for (uint32 count = random.NextUInt32Below(40); count-- > 0;) {
                pool.Draw(random.NextUInt32Below(pages));
            }

            if (random.NextUInt32Below(rare) == 0) {
                pool.Overflow();
            }

            badSeen += pool.BadPages() != 0 ? 1u : 0u;
            if (pool.redraw.IsIdle()) {
                ++idleFrames;
                CHECK(pool.BadPages() == 0);
            }
        }

        // 창이 하한에 머문 두 바퀴와, 마치는 것을 아는 프레임들이다.
        const uint32 limit = 2 * (pages / VirtualShadowRedrawMinPages + 2);
        for (uint32 frame = 0; frame < limit && !pool.redraw.IsIdle(); ++frame) {
            (void)pool.Begin();
        }

        CHECK(pool.redraw.IsIdle() && pool.BadPages() == 0);
    }

    CHECK(idleFrames > 100 && badSeen > 100);
}

} // namespace virtual_shadow_redraw_tests_file
