// Films a show: the engine, the bank and the renderer as in a player, but for a clock that waits for them. blood/film is the reference.
//
// The bank and the engine go on in steps of a 120th of a second or less, however many pictures a second the film has, and the bank takes no
// step before the last one is done. So the same show and seed give the same film, and one with half the pictures has every second picture
// of the other.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/scene.h"
#include "core/show.h"
#include "engine/engine.h"
#include "film/plan.h"

namespace film {

// What a film needs from the parts of the other packages: the show's folder as it was when the film was begun, the bank with its threads,
// and the renderer in an OpenGL context that is current on the thread that calls. To join them, write one of these and give it to `make`:
//
// - `open`: the folder is read to its end once, the catalog given to the bank, a context made on a window that is never shown, and a
//   canvas of the film's size.
// - `ready`: what the player does with bank, loader and renderer in each frame, `held` and `forget` with it. True once everything that the
//   next moment needs is there, pictures on the card and the next themes loaded.
// - `draw`: lays the frame's words out and waits for their letters, then draws into the canvas.
class Studio {
public:
    virtual ~Studio() = default;
    virtual core::Bank& bank() = 0;
    virtual const core::Show& show() const = 0;
    virtual const std::vector<engine::Entry>& patterns() const = 0;
    virtual std::string_view source(std::uint32_t pattern) const = 0;
    // The show goes on by `elapsed_ns`, which is 0 when this is asked again for the same step. Never waits.
    virtual bool ready(std::uint64_t elapsed_ns, engine::Engine& e) = 0;
    // Another number whenever loading has got anywhere.
    virtual std::uint64_t progress() const = 0;
    // Waits a little, until something may have been loaded.
    virtual void wait() = 0;
    // The frame as a texture as large as the film, with OpenGL's first row at the bottom. 0 if it cannot be.
    virtual unsigned draw(const core::Frame& frame) = 0;
    // What is worth telling the owner, once the film is done.
    virtual std::vector<std::string> notes() const = 0;
};

// Null, and why. `width` and `height` are the film's.
using Open = std::function<std::unique_ptr<Studio>(const Plan& plan, std::string& why)>;

// Makes the film, and puts what is worth telling the owner into `notes`. False, and why: nothing of the film is left then. `stop` is called
// for each picture, and while waiting for one, with the pictures done so far. True stops the film, with an empty `why`.
bool make(const Plan& p, const Open& open, const std::function<bool(std::uint64_t done)>& stop, std::vector<std::string>& notes, std::string& why);

// Steps of the bank and the engine for each picture.
std::uint32_t steps(std::uint32_t fps);
// Samples for each ear that go with picture `k`.
std::uint64_t samples(std::uint64_t k, std::uint32_t fps);

// Tells a slow disk from something that never comes.
class Patience {
public:
    // Whether to go on waiting at `now`, when loading has got as far as `progress`.
    bool lasts(std::uint64_t now, std::uint64_t progress);

private:
    bool begun_ = false;
    std::uint64_t seen_ = 0, since_ = 0;
};

}  // namespace film
