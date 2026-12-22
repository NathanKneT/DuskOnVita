#pragma once
// Numbered places for what a game tick that nobody sees leaves out (patches/dusklight/0093 and 0094).
//
// The owner is an object of the game: it holds the number of its place (0: none) where it has room, and it
// may go away with its heap, without a word. So a place is free when it was given back, or when its owner no
// longer holds its number: what is there now holds another one, or was written over. Reading an owner that
// is gone is harmless here: the game's heaps stay mapped, and an old number that is still there only keeps
// its place a little longer. Game thread only.
//
// No game header here; tests/fast_hidden_weights_test.cpp and tests/fast_hidden_lines_test.cpp run it under
// the game's own code.

namespace twv::vita {
// Place has a member `owner`, a pointer.
template <class Place, unsigned Max>
class KeptPlaces {
public:
    // The place that this owner holds by this number; null for none, or for a number that is not its own.
    Place* of(unsigned number, const void* owner) {
        return number - 1u < Max && places[number - 1].owner == owner ? &places[number - 1] : nullptr;
    }
    // A free place's number, or 0. held(owner): the number that the owner holds now.
    template <class Held>
    unsigned take(Held held) {
        if (count == 0) {
            if (wait != 0) {
                --wait;
                return 0;
            }
            for (unsigned number = Max; number != 0; --number) {
                const auto owner = places[number - 1].owner;
                if (owner == nullptr || held(owner) != number) {
                    places[number - 1].owner = nullptr;
                    list[count++] = static_cast<unsigned short>(number);
                }
            }
            if (count == 0) {
                wait = Max; // all of them in use: not looked at again for a while
                return 0;
            }
        }
        return list[--count];
    }
    Place& operator[](unsigned number) { return places[number - 1]; }
    // The owner no longer holds the number.
    void give(unsigned number) {
        places[number - 1].owner = nullptr;
        list[count++] = static_cast<unsigned short>(number);
    }

private:
    Place places[Max] = {};
    unsigned short list[Max] = {}; // the free ones that are known, the last given back first
    unsigned count = 0, wait = 0;
};
}
