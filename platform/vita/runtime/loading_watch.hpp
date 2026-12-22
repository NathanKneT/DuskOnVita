#pragma once
// When a new place is there: for the receipt area_ready (area_probe.cpp), and for the shaders the game waits for
// (--vita-shader-wait=entry). No game header: tests/background_compile_test.cpp runs it.
namespace twv::vita {
// From an area change to the first frame end with the new place's own Link and nothing left to create. The game makes
// the room, its people and its objects one request at a time, and Link is there before his own files are read.
class LoadingWatch {
public:
    // A request that never ends does not hold the place any longer than this after Link.
    static constexpr unsigned PatienceFrames = 600;
    void begin(unsigned frame) { state = OldLink, change = frame, here = false; }
    // link: the game has one; pending: its creation requests. True once, when the place is there.
    bool step(unsigned frame, bool link, int pending) {
        if (state == OldLink && !link) state = NoLink;
        else if (state == NoLink && link) state = Link, came = frame, here = true;
        if (state != Link || (pending && frame - came < PatienceFrames)) return false;
        state = Nothing;
        return true;
    }
    // Since the area change.
    unsigned frames(unsigned frame) const { return frame - change; }
    bool link_here() const { return here; }

private:
    enum { Nothing, OldLink, NoLink, Link } state = Nothing;
    unsigned change = 0, came = 0;
    bool here = false;
};
}
