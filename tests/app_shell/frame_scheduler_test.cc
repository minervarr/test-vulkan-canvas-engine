// The on-demand frame contract as a state machine: no event -> no frame,
// input -> exactly one, animation -> frames until it stops, bake -> exactly one
// extra. Pure: no host, no Vulkan.
#undef NDEBUG
#include "frame_scheduler.hh"
#include <cassert>

int main() {
    // The first frame is owed, then silence.
    {
        FrameScheduler s;
        assert(s.haveWork());
        assert(s.takeFrame());
        for (int i = 0; i < 1000; ++i) { assert(!s.haveWork()); assert(!s.takeFrame()); }
        assert(s.framesTaken() == 1);
    }
    // Input (any number before the frame is taken) -> one frame.
    {
        FrameScheduler s; (void)s.takeFrame();
        s.requestFrame(); s.requestFrame(); s.requestFrame();
        assert(s.haveWork());
        assert(s.takeFrame());
        s.endFrame(false);
        assert(!s.haveWork() && !s.takeFrame());
        assert(s.framesTaken() == 2);
    }
    // Animation: frames continue exactly while each frame reports "animating".
    {
        FrameScheduler s; (void)s.takeFrame();
        s.requestFrame();
        int drawn = 0;
        while (s.takeFrame()) {
            ++drawn;
            s.endFrame(/*animating=*/drawn < 5);
            assert(drawn <= 5);
        }
        assert(drawn == 5);
        assert(!s.haveWork());
    }
    // Text bake: one extra frame, and none after it unless it bakes again.
    {
        FrameScheduler s; (void)s.takeFrame();
        s.requestFrame();
        assert(s.takeFrame());
        s.endFrame(false, /*atlasBaked=*/true);
        assert(s.takeFrame());          // the extra frame
        s.endFrame(false, false);       // nothing baked this time
        assert(!s.takeFrame());
        // Several bakes before the frame is taken are still one frame.
        s.noteTextAtlasBaked(); s.noteTextAtlasBaked();
        assert(s.takeFrame() && !s.takeFrame());
    }
    // Continuous is the explicit opt-in, and turns back off cleanly.
    {
        FrameScheduler s; (void)s.takeFrame();
        assert(!s.haveWork());
        s.setContinuous(true);
        assert(s.haveWork());
        for (int i = 0; i < 10; ++i) assert(s.takeFrame());
        s.setContinuous(false);
        assert(!s.haveWork() && !s.takeFrame());
    }
    return 0;
}
