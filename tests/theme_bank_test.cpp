// ThemeBank tiered-selection regression test.
//
// WHY THIS EXISTS. Tier-weighted selection shipped delivering 4.44% of its intended
// distribution with 75% of frames stale repeats (commit f32631c). It had been "verified"
// against 300 images inheriting 300 -- equal tier sizes, where tier SIZE and tier WEIGHT
// agree by construction, which is precisely the configuration the defect is invisible in.
// The defect was that get_image picked a tier by WEIGHT while do_load filled the cache
// from a flat, tier-blind shuffler, so residency tracked SIZE: the tier the weights
// favoured was usually not in RAM when it came up, and every miss silently repeated the
// previous frame. Both halves only show when size and weight DISAGREE, so every case here
// uses a small tier inheriting a much larger one.
//
// NOT headless: ThemeBank::get_image uploads through Image::ensure_texture_uploaded, which
// needs a CURRENT OpenGL context (but not a window -- sf::Context is enough). Labelled
// `gpu` in ctest so `ctest -LE gpu` stays green on a GPU-less runner, and it skips loudly
// with success if no context can be made.
//
// No RNG seed exists (util.h's get_mersenne_twister is seeded from std::random_device), so
// every assertion here is a PROPERTY with a statistical band, never a pick sequence. A seed
// API is deliberately not added: it is a durable API change whose main use would be exactly
// the sequence-freezing tests this file must not become.
#include <common/media/image.h>
#include <common/session.h>
#include <common/session_json.h>
#include <common/trance.pb.h>
#include <trance/theme_bank.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#pragma warning(push, 0)
#include <SFML/OpenGL.hpp>
#include <SFML/Window.hpp>
#pragma warning(pop)

namespace
{
  // See test_cache_residency: an observed flake rate of ~0.33% against a defect that
  // produced 66-80%, so 2% separates them by more than an order of magnitude.
  const double kMaxRepeatRate = 0.02;

  int g_fail = 0;
  void check(bool ok, const std::string& what)
  {
    std::cout << (ok ? "  ok  " : "FAIL  ") << what << "\n";
    if (!ok) ++g_fail;
  }

  // Scratch directory under the system temp dir, like session_json_test: safe to run
  // repeatedly and in parallel with the rest of the suite, and never touches the repo.
  std::filesystem::path scratch_root()
  {
    auto p = std::filesystem::temp_directory_path() / "trance_theme_bank_test";
    std::filesystem::create_directories(p);
    return p;
  }

  void write_file(const std::filesystem::path& path, const std::string& content)
  {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f{path, std::ios::binary};
    f << content;
  }

  // Fixtures as byte arrays rather than checked-in binaries. The WIDTH is the tier tag:
  // ThemeBank exposes no per-pick provenance, but Image::width() survives the whole
  // load -> upload -> copy path, so writing each tier at a different width is enough to
  // tell which tier a drawn frame came from without instrumenting the class under test.
  const uint32_t kParentWidth = 1;
  const uint32_t kOwnWidth = 2;

  // 1x1 RGBA PNG.
  const unsigned char kPng1x1[] = {
      0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
      0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
      0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78,
      0xda, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x56, 0xc7,
      0x2f, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

  // 2x1 RGBA PNG.
  const unsigned char kPng2x1[] = {
      0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
      0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
      0x00, 0xf4, 0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00, 0x0e, 0x49, 0x44, 0x41, 0x54, 0x78,
      0xda, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x84, 0x01, 0x11, 0xf7, 0x03, 0xfd, 0xfe,
      0xad, 0xbb, 0x99, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60,
      0x82};

  void write_png(const std::filesystem::path& path, const unsigned char* data, std::size_t size)
  {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f{path, std::ios::binary};
    f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
  }

  // A 2-frame 1x1 GIF89a, hand-assembled: header, 1x1 logical screen with a 2-colour
  // global table (black, white), then two frames each wrapped in a graphics-control
  // extension carrying a 10/100s delay, each one LZW-coded pixel. Written out rather than
  // checked in as a binary for the same reason as the PNGs above -- and because the
  // animation-leak case needs a file the real GifStreamer will actually open.
  const unsigned char kGif2Frame[] = {
      'G',  'I',  'F',  '8',  '9',  'a',              // header
      0x01, 0x00, 0x01, 0x00, 0xf0, 0x00, 0x00,       // 1x1, global table of 2, bg 0
      0x00, 0x00, 0x00, 0xff, 0xff, 0xff,             // palette: black, white
      0x21, 0xf9, 0x04, 0x00, 0x0a, 0x00, 0x00, 0x00, // GCE, delay = 10 (0.1s)
      0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,  // image descriptor
      0x02, 0x02, 0x44, 0x01, 0x00,                   // LZW: clear, index 0, end
      0x21, 0xf9, 0x04, 0x00, 0x0a, 0x00, 0x00, 0x00, // GCE, delay = 10 (0.1s)
      0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,  // image descriptor
      0x02, 0x02, 0x4c, 0x01, 0x00,                   // LZW: clear, index 1, end
      0x3b};                                          // trailer

  // The same animation at WIDTH 2 (2x1, 2 frames, 10/100s delays) so a frame's provenance
  // is readable off Image::width() exactly like the PNG fixtures: width 1 = theme "anim",
  // width 2 = theme "anim2". Generated by PIL and embedded verbatim.
  const unsigned char kGif2Frame2x1[] = {
      0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x01, 0x00, 0x81, 0x00, 0x00,
      0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21,
      0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30,
      0x03, 0x01, 0x00, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x00, 0x0a, 0x00, 0x00, 0x00,
      0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0x08, 0x05, 0x00,
      0x01, 0x00, 0x08, 0x08, 0x00, 0x21, 0xf9, 0x04, 0x01, 0x0a, 0x00, 0x01, 0x00,
      0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01, 0x00, 0x81, 0xff, 0xff, 0xff,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x05, 0x00, 0x01,
      0x00, 0x08, 0x08, 0x00, 0x3b};

  // A real synthetic media tree plus the session that describes it:
  //
  //   <root>/media/          parent_count 1x1 PNGs   -> theme "media"
  //   <root>/media/own/      own_count    2x1 PNGs   -> theme "media/own", inherits "media"
  //
  // Loaded through load_session_json rather than hand-built protos so the tier layout under
  // test is the one the real loader derives (resolve_theme_inheritance), not a
  // reimplementation of it that could agree with a broken runtime. auto_rescan is turned OFF
  // so folder discovery cannot add themes behind the test's back.
  struct Fixture {
    std::filesystem::path root;
    trance_pb::Session session;
    trance_pb::System system;
    SessionJsonSidecar sidecar;
    std::unique_ptr<ThemeBank> bank;
  };

  std::string enabled_theme_json(uint32_t own_weight, uint32_t parent_weight)
  {
    // A tier's weight is the rotation weight of the theme it came FROM, falling back to 1
    // when that theme carries none (theme_bank.cpp set_program). So "own 4 : parent 1" is
    // expressible either by weighting only the child, or by weighting both.
    std::string s = R"({ "theme_name": "media/own", "random_weight": )" +
        std::to_string(own_weight) + " }";
    if (parent_weight) {
      s += R"(, { "theme_name": "media", "random_weight": )" + std::to_string(parent_weight) + " }";
    }
    return s;
  }

  Fixture make_fixture(const std::string& name, int own_count, int parent_count,
                       uint32_t image_cache_size, const std::string& enabled)
  {
    Fixture fx;
    fx.root = scratch_root() / name;
    // remove_all at the START, not the end: a failing case leaves its tree on disk to be
    // inspected.
    std::filesystem::remove_all(fx.root);
    for (int i = 0; i < parent_count; ++i) {
      write_png(fx.root / "media" / ("p" + std::to_string(i) + ".png"), kPng1x1, sizeof(kPng1x1));
    }
    for (int i = 0; i < own_count; ++i) {
      write_png(fx.root / "media" / "own" / ("o" + std::to_string(i) + ".png"), kPng2x1,
                sizeof(kPng2x1));
    }
    write_file(fx.root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [ )json"} +
                               enabled + R"json( ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": {
    "media": { "scan": "media" },
    "media/own": { "scan": { "dir": "media/own", "inherit": true } }
  }
})json");

    fx.session =
        load_session_json((fx.root / "s.session.json").string(), fx.root.string(), fx.sidecar);
    fx.system = get_default_system();
    fx.system.set_image_cache_size(image_cache_size);
    // ThemeBank's constructor loads its initial active themes SYNCHRONOUSLY (the
    // `while (!all_loaded()) do_reconcile(theme)` loop), so nothing here has to race the
    // async loader -- and async_update() is deliberately never called, which keeps the
    // resident set fixed for the duration of a measurement.
    fx.bank = std::make_unique<ThemeBank>(fx.root.string(), fx.session, fx.system,
                                          fx.session.program_map().at("p"), fx.sidecar.theme_tiers);
    return fx;
  }

  // Asserts the loader produced the two-tier layout the runtime is being tested against.
  // Without this a silent change in resolve_theme_inheritance would turn every case below
  // into a vacuous flat-pool test that still passes -- which is the same class of mistake
  // (structurally cannot observe the defect) that let the original bug ship.
  void check_tier_layout(const Fixture& fx, uint32_t own_count, uint32_t parent_count)
  {
    auto it = fx.sidecar.theme_tiers.find("media/own");
    bool ok = it != fx.sidecar.theme_tiers.end() && it->second.size() == 2 &&
        it->second[0] == std::make_pair(std::string{"media/own"}, own_count) &&
        it->second[1] == std::make_pair(std::string{"media"}, parent_count);
    check(ok, "loader derives a 2-tier pool: own " + std::to_string(own_count) +
              " then inherited " + std::to_string(parent_count));
    check(fx.session.theme_map().at("media/own").image_path_size() ==
              static_cast<int>(own_count + parent_count),
          "the inheriting theme's pool is the union of both tiers");
  }

  struct Sample {
    std::size_t picks = 0;
    std::size_t own = 0;      // drawn from tier 0 (the 2x1 fixtures)
    std::size_t repeats = 0;  // same GL texture as the immediately-previous pick
    std::size_t blank = 0;    // no image, or an image with no uploaded texture
    std::set<uint32_t> distinct;

    double own_share() const
    {
      return picks ? double(own) / double(picks) : 0.;
    }
    double repeat_share() const
    {
      return picks ? double(repeats) / double(picks) : 0.;
    }
  };

  // Image::texture() is the per-image GL name, and it is stable identity here: textures are
  // only ever recycled through Image::delete_textures(), which this test never calls, and no
  // unload runs while sampling.
  Sample sample(ThemeBank& bank, std::size_t picks)
  {
    Sample s;
    uint32_t previous = 0;
    for (std::size_t i = 0; i < picks; ++i) {
      Image image = bank.get_image(false);
      ++s.picks;
      if (!image || !image.texture()) {
        ++s.blank;
        continue;
      }
      if (image.width() == kOwnWidth) {
        ++s.own;
      }
      if (previous && image.texture() == previous) {
        ++s.repeats;
      }
      previous = image.texture();
      s.distinct.insert(image.texture());
    }
    return s;
  }

  void report(const std::string& label, const Sample& s)
  {
    std::cout << "  [" << label << "] picks=" << s.picks << " own=" << std::fixed
              << std::setprecision(2) << 100. * s.own_share() << "% repeats=" << 100.
            * s.repeat_share() << "% blank=" << s.blank << " distinct=" << s.distinct.size()
              << std::defaultfloat << "\n";
  }

  // ------------------------------------------------------------------------------------
  // CASE 1 -- CACHE RESIDENCY.
  //
  // Failure mode: the cache is filled with a distribution the draw does not sample from, so
  // most picks land on an index that is in the pool but not in RAM. get_image then repeats
  // the previous frame (or hands back an un-uploaded image), and the same tier is free to
  // miss again on the very next call. Pre-fix this collapsed a 120-image pool to a handful
  // of stale frames; the shipped measurement was 75% repeats.
  //
  // The pool is 7.5x the cache on purpose: with pool <= cache everything is resident and the
  // assertion cannot fail whatever the load path does.
  // ------------------------------------------------------------------------------------
  void test_cache_residency()
  {
    auto fx = make_fixture("residency", 20, 100, 16, enabled_theme_json(4, 0));
    check_tier_layout(fx, 20, 100);

    auto s = sample(*fx.bank, 300);
    report("residency", s);
    check(s.blank == 0, "every pick returns an image with an uploaded GL texture");
    // A near-zero bound, NOT zero. The original claim here was that the 8-deep recency
    // demotion over 16 resident images makes a consecutive repeat impossible -- that was
    // wrong, and this assertion flaked once at 1 repeat in 300 (0.33%). The residency set
    // is not static while sampling, so the ring can briefly leave a tier with a single
    // un-demoted candidate. Bound it at 2% instead of asserting a false invariant: the
    // defect this catches produced 66-80% repeats, so the discriminating power is intact
    // and the flake is absorbed.
    check(s.repeats <= kMaxRepeatRate * 300,
          "consecutive-repeat rate stays under 2% (the defect measured 66-80%)");
    // 16 cache slots, all of which the 8-deep recency ring rotates through over 300 picks.
    // 14 leaves room for two stragglers without leaving room for a collapse.
    check(s.distinct.size() >= 14,
          "at least 14 distinct textures appear over 300 picks (cache is 16)");
  }

  // ------------------------------------------------------------------------------------
  // CASE 2 -- TIER MIX WITH UNEQUAL SIZES. The case the original 300-vs-300 test
  // structurally could not catch.
  //
  // 10 own images inheriting 280, weighted 4:1 in favour of the small tier, cache 21 --
  // the feature's own motivating configuration and the one the 4.44% figure was measured at.
  //
  // Failure mode: the mix is decided by how many files each folder happens to hold instead
  // of by the rotation weights, so a small folder inheriting a big one is drowned. Tier
  // SIZE and tier WEIGHT only disagree when the tiers differ in size, which is why equal
  // tiers can never observe this.
  //
  // BAND. The tier draw is an independent weighted coin per pick, so the own-tier share is
  // Binomial(n=3000, p=0.8): sigma = sqrt(p(1-p)/n) = 0.73 percentage points. The band
  // [70%, 90%] is +/-10 points = 13.7 sigma, generous enough to absorb the fall-through
  // that fires when the chosen tier has nothing resident. A flat, size-proportional union
  // draws the own tier 10/290 = 3.4% of the time -- 105 sigma below the band -- and the
  // shipped defect measured 4.44%. Both are far outside; nothing near the boundary is
  // being adjudicated.
  // ------------------------------------------------------------------------------------
  void test_tier_mix_with_unequal_sizes()
  {
    auto fx = make_fixture("tier_mix", 10, 280, 21, enabled_theme_json(4, 0));
    check_tier_layout(fx, 10, 280);

    auto s = sample(*fx.bank, 3000);
    report("tier_mix 4:1", s);
    check(s.blank == 0, "every pick returns an image with an uploaded GL texture");
    check(s.repeats <= kMaxRepeatRate * 3000,
          "consecutive-repeat rate stays under 2% (the defect measured 80%)");
    check(s.own_share() >= .70 && s.own_share() <= .90,
          "a 10-image tier inheriting 280 at 4:1 takes 70-90% of frames "
          "(size-proportional would be 3.4%)");
  }

  // ------------------------------------------------------------------------------------
  // CASE 3 -- THE WEIGHT IS LIVE.
  //
  // Failure mode: the F2 panel's rotation-weight slider moves and the mix does not follow.
  // set_program refreshes tier_weights from the program's enabled_theme rows, and that is
  // the ONLY thing that connects the user-facing weight to the tier draw; nothing else
  // exercises it. A tier layout captured once at construction would pass both cases above
  // and still leave the slider dead.
  //
  // It also pins the direction: a runtime that simply always preferred tier 0, or that
  // ignored the weights and used pool order, satisfies case 2 and fails here.
  //
  // Same bank, no reload -- so this is genuinely the live re-weight path and not a second
  // construction. Reversing to 1:4 puts the parent tier on 80%; the own share should fall
  // to ~20%. Binomial(3000, 0.2) has the same 0.73-point sigma, so the [10%, 30%] band is
  // 13.7 sigma either side, and the pre-reweight value of ~80% is 82 sigma above it.
  // ------------------------------------------------------------------------------------
  void test_weight_change_moves_the_mix()
  {
    auto fx = make_fixture("reweight", 10, 280, 21, enabled_theme_json(4, 0));
    auto before = sample(*fx.bank, 3000);
    report("reweight 4:1", before);
    check(before.own_share() >= .70 && before.own_share() <= .90,
          "baseline: own tier takes 70-90% at 4:1");

    trance_pb::Program reversed = fx.session.program_map().at("p");
    reversed.clear_enabled_theme();
    auto* own = reversed.add_enabled_theme();
    own->set_theme_name("media/own");
    own->set_random_weight(1);
    auto* parent = reversed.add_enabled_theme();
    parent->set_theme_name("media");
    parent->set_random_weight(4);
    fx.bank->set_program(reversed);

    auto after = sample(*fx.bank, 3000);
    report("reweight 1:4", after);
    check(after.blank == 0, "every pick still returns an uploaded texture after a re-weight");
    check(after.own_share() >= .10 && after.own_share() <= .30,
          "reversing the rotation weights to 1:4 moves the own tier to 10-30% of frames");
  }
  // ------------------------------------------------------------------------------------
  // CASE 4 -- ANIMATIONS STAY IN THEIR OWN THEME.
  //
  // Failure mode (reported live: "a lot of hypno gifs loading in folders that contain
  // none"): ThemeInfo::animation_shuffler expresses membership as "my indices are at
  // priority 1, everyone else's are at 0", and Shuffler::next() draws from the highest
  // OCCUPIED level. A theme with no animations of its own has nothing above 0, so the top
  // level is the entire session's animation list and every pick is some other theme's --
  // which do_load_animation then opens straight off disk. Images have a residency check
  // that mostly absorbs the same fall-through; animations have nothing.
  //
  // Two halves, and the second is the one that keeps the fix honest: returning nothing
  // unconditionally would satisfy the first on its own.
  //
  // No statistical band here. This is a hard invariant -- an animation-less theme must
  // NEVER produce a frame -- so one leak in any number of attempts is a failure.
  // ------------------------------------------------------------------------------------
  struct AnimFixture {
    std::filesystem::path root;
    trance_pb::Session session;
    trance_pb::System system;
    SessionJsonSidecar sidecar;
    std::unique_ptr<ThemeBank> bank;
  };

  // <root>/anim/a.gif   -> theme "anim"  (the only animation in the session)
  // <root>/still/o.png  -> theme "still" (images only)
  // `enabled` names which of the two the program rotates, so the same tree can be run
  // both ways -- the leak is a property of which theme is ACTIVE, not of the tree.
  AnimFixture make_anim_fixture(const std::string& name, const std::string& enabled)
  {
    AnimFixture fx;
    fx.root = scratch_root() / name;
    std::filesystem::remove_all(fx.root);
    write_png(fx.root / "still" / "o.png", kPng2x1, sizeof(kPng2x1));
    write_file(fx.root / "anim" / "a.gif",
               std::string{reinterpret_cast<const char*>(kGif2Frame), sizeof(kGif2Frame)});
    // A theme whose only file is a .png the decoder cannot read. It therefore has a
    // non-zero image COUNT (so it is drawable, stays in the rotation, and is not treated
    // as animation-only) but can never make an image resident -- the one configuration in
    // which a lane genuinely has nothing to hand back. Case 5 needs it: the never-black
    // fallback is only distinguishable from a real pick when a real pick is impossible.
    write_file(fx.root / "broken" / "b.png", "this is not a png");
    write_file(fx.root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [ )json"} +
                   enabled + R"json( ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": { "anim": { "scan": "anim" }, "still": { "scan": "still" },
                 "broken": { "scan": "broken" } }
})json");
    fx.session =
        load_session_json((fx.root / "s.session.json").string(), fx.root.string(), fx.sidecar);
    fx.system = get_default_system();
    fx.bank = std::make_unique<ThemeBank>(fx.root.string(), fx.session, fx.system,
                                          fx.session.program_map().at("p"), fx.sidecar.theme_tiers);
    return fx;
  }

  // ------------------------------------------------------------------------------------
  // CASE 5 -- A LANE'S THEME CHANGE IS DETECTABLE, AND THE NO-FALLBACK FETCH IS HONEST.
  //
  // Failure mode (reported live: "a single image of the unloaded theme gets stuck on"):
  // an `image` effect captures ONE Image into a register and the render block redraws it
  // until that effect fires again. Image is ref-counted, so a frame of a theme that has
  // since been unloaded stays perfectly valid and keeps displaying. The renderer can only
  // notice if the bank tells it the lane's theme changed -- hence lane_generation.
  //
  // The subtle half, and the reason this case exists rather than just the counter: the
  // refresh must not accept get_image's never-black fallback as a fresh pick. That
  // fallback returns the PREVIOUS theme's frame and operator bool cannot tell it from a
  // real one, so stamping it as current would mark the register up-to-date while it still
  // held the dead theme's image -- and it would never retry. get_current_theme_image is
  // the honest fetch: content from the lane's CURRENT theme, or nothing.
  //
  // Provenance is checked by fixture WIDTH (gif 1x1, still 2x1), not by emptiness.
  // ------------------------------------------------------------------------------------
  void test_theme_change_is_detectable()
  {
    auto fx = make_anim_fixture("lane_gen",
                                R"({ "theme_name": "still", "random_weight": 1 },)"
                                R"({ "theme_name": "broken", "random_weight": 1 })");

    auto lane_theme = [&](bool alternate) {
      auto snap = fx.bank->debug_snapshot();
      return snap.slots[alternate ? 2 : 1].name;
    };

    const std::string before_theme = lane_theme(false);
    const uint32_t before_gen = fx.bank->lane_generation(false);

    // A swap is rate-limited (change_themes sets a 500-update cooldown that async_update
    // drains), so this needs a generous pump rather than a few iterations. Runs the full
    // count rather than stopping at the first swap, to sample both themes in the lane.
    std::size_t dishonest = 0;
    std::size_t wrong_provenance = 0;
    std::size_t broken_samples = 0;
    bool swapped = false;
    for (int i = 0; i < 6000; ++i) {
      fx.bank->async_update();
      fx.bank->advance_frames();
      fx.bank->change_themes();
      swapped = swapped || lane_theme(false) != before_theme;

      // Pull on every iteration, the way the renderer does. This is what LOADS the gun:
      // it keeps the lane's last-good frame populated with the good theme's image, so
      // that when the lane later holds "broken" there is something for a dishonest
      // fallback to hand back. Without it the check below is vacuous -- the fallback
      // returns an empty image and looks identical to the honest answer.
      bool from_current = true;
      fx.bank->get_image(false, &from_current);
      if (from_current != (lane_theme(false) == "still")) {
        ++wrong_provenance;
      }

      // THE assertion. While the lane holds "broken" -- a theme that can never make an
      // image resident -- an honest fetch has exactly one correct answer: nothing. The
      // never-black fallback would answer with "still"'s 2x1 PNG instead, and
      // Image::operator bool() cannot tell those apart, which is precisely why a caller
      // must not infer freshness from it. Sampled by WIDTH so a wrong answer is
      // identified, not merely detected.
      if (lane_theme(false) == "broken") {
        ++broken_samples;
        Image honest = fx.bank->get_current_theme_image(false);
        if (honest) {
          ++dishonest;
        }
      }
    }

    check(swapped, "the primary lane's theme changes when two themes are enabled "
                   "(otherwise the rest of this case proves nothing)");
    check(wrong_provenance == 0,
          "get_image marks current-theme picks as fresh and last-good fallback as stale");
    check(broken_samples > 0,
          "the lane actually held the unloadable theme at some point (" +
              std::to_string(broken_samples) + " samples) -- without this the assertion "
              "below is vacuous");
    check(fx.bank->lane_generation(false) != before_gen,
          "lane_generation moves when the lane's theme changes, so a holder of a captured "
          "image can tell that what it is holding went stale");
    check(dishonest == 0,
          "on a theme that can produce nothing, get_current_theme_image returns nothing "
          "rather than passing off another theme's last-good frame as a fresh pick "
          "(violations: " + std::to_string(dishonest) + "/" +
              std::to_string(broken_samples) + ")");
  }

  void test_animations_stay_in_their_theme()
  {
    {
      auto fx = make_anim_fixture("anim_leak",
                                  R"({ "theme_name": "still", "random_weight": 1 })");
      check(fx.session.theme_map().at("anim").animation_path_size() == 1,
            "the loader put the .gif in the anim theme (otherwise this proves nothing)");
      check(fx.session.theme_map().at("still").animation_path_size() == 0,
            "the still theme has no animations of its own");
      // Asserted by PROVENANCE, not by emptiness: a stills-only theme asked to animate
      // now legitimately hands back one of its OWN stills (see below), so "returned
      // something" no longer distinguishes the leak. The fixtures are tagged by width --
      // the gif is 1x1 and the still theme's only PNG is 2x1 -- so a width-1 frame under
      // the still theme can only have come from the other theme's folder.
      //
      // async_update() is what asks for the next streamer, so it is what drives
      // do_load_animation. Both lanes, repeatedly: one pass could miss by luck, and a
      // uniform draw over a one-animation pool cannot miss at all once it is reached.
      std::size_t leaked = 0;
      for (int i = 0; i < 50; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        for (bool alt : {false, true}) {
          Image frame = fx.bank->get_animation(alt);
          if (frame && frame.width() == kParentWidth) {
            ++leaked;
          }
        }
      }
      check(leaked == 0, "a theme with no animations never draws another theme's gif "
                         "(leaked on " + std::to_string(leaked) + "/100 attempts)");

      // ...and it must not go BLACK either. Refusing the foreign gif is only half the
      // rule: an `anim` draw op landing on a theme that owns no animations has to fall
      // back to that theme's own stills. Removing the leak WITHOUT this is what put black
      // screens on screen, and most themes in a real corpus are stills-only, so this is
      // the common path rather than an edge case.
      std::size_t blank = 0;
      for (int i = 0; i < 50; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        Image frame = fx.bank->get_animation(false);
        if (!frame || !frame.texture()) {
          ++blank;
        }
      }
      check(blank == 0, "asked to animate, a stills-only theme draws its own stills "
                        "instead of nothing (blank on " + std::to_string(blank) + "/50)");
    }
    {
      auto fx = make_anim_fixture("anim_own",
                                  R"({ "theme_name": "anim", "random_weight": 1 })");
      // The other half: the guard rejects FOREIGN animations, not all of them. The
      // AsyncStreamer constructor fills its buffer synchronously, so the frame is there
      // before the first async_update.
      bool got_frame = static_cast<bool>(fx.bank->get_animation(false));
      for (int i = 0; !got_frame && i < 50; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        got_frame = static_cast<bool>(fx.bank->get_animation(false));
      }
      check(got_frame, "the theme that owns the gif still draws it");

      // The other half of "never black": this theme has NO stills at all, so every
      // `image` draw op has to be served from its gifs. (get_image has done this for a
      // long time; it is asserted here because the fallback chain was rebuilt around it.)
      std::size_t blank = 0;
      for (int i = 0; i < 50; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        Image frame = fx.bank->get_image(false);
        if (!frame || !frame.texture()) {
          ++blank;
        }
      }
      check(blank == 0, "asked for an image, an animation-only theme draws its gif "
                        "instead of nothing (blank on " + std::to_string(blank) + "/50)");

      auto snap = fx.bank->debug_snapshot();
      check(snap.slots[1].total == 0 && snap.slots[1].animations == 1,
            "the debug snapshot reports 0 images AND 1 animation, so an all-gif theme "
            "cannot read as an empty one");
      check(fx.bank->lane_is_animation_only(false),
            "the lane reports itself animation-backed, so the renderer knows to re-read "
            "the live frame instead of holding the captured one");

      // The frames must actually MOVE, at the rate the file asks for. The fixture gif is
      // two frames at a 10/100s delay each and the program runs at 120 content ticks a
      // second, so one second of ticks is 120/12 = 10 advances. Asserted as a band, but a
      // narrow one: this is arithmetic, not sampling -- there is no RNG in the path. It
      // discriminates against the ways this goes wrong: the old fixed-rate counter ran
      // every animation at a flat 15fps regardless of the file (15 advances), a broken
      // delay advances every tick (120), and a frozen lane never advances (0).
      std::size_t advances = 0;
      uint32_t previous = 0;
      for (int i = 0; i < 120; ++i) {
        fx.bank->advance_frames();
        Image frame = fx.bank->get_animation(false);
        const uint32_t texture = frame ? frame.texture() : 0;
        if (previous && texture && texture != previous) {
          ++advances;
        }
        previous = texture;
      }
      check(advances >= 8 && advances <= 12,
            "a 10-frames-per-second gif advances ~10 frames in a second of content time "
            "(saw " + std::to_string(advances) + ", want 8-12)");
    }
  }
  // ------------------------------------------------------------------------------------
  // CASE 6 -- A LANE'S ANIMATION FOLLOWS THE LANE'S THEME ACROSS A SWAP.
  //
  // Failure mode (reported live: pinned animation-only theme + slow_flash "stuck on
  // showing something in the UNLOADED slot of the themebank"): each lane's AsyncStreamer
  // preloads its next streamer under whatever theme occupies the lane AT LOAD TIME. When
  // advance_theme() later changes the lane's theme, the force-switch installs that
  // preloaded streamer -- an animation of the OUTGOING theme, which for the primary lane
  // is now slot 0, "unloading". With no change_animation traffic on the lane (slow_flash
  // never sends any for the alternate lane) nothing ever corrects it, so the lane plays
  // the wrong theme's animation until the NEXT swap installs the next stale streamer.
  // For an animation-only theme every `image` draw re-reads the live frame
  // (VisualApiImpl::render_image), so the wrong content is the whole screen.
  //
  // Two animation-only themes tagged by WIDTH (anim = 1x1 gif, anim2 = 2x1 gif). The
  // loop mirrors slow_flash's alternate lane: it never calls change_animation. After
  // each observed lane change a grace window absorbs the async reload; past it, every
  // frame the lane serves must belong to the theme the lane says it holds.
  //
  // get_current_theme_image is held to the strict form of the same rule -- its whole
  // contract is "this lane's CURRENT theme, or nothing" (it feeds the captured-register
  // refresh), so ONE foreign frame from it at ANY time is a failure: a register would be
  // stamped fresh while holding the dead theme's content.
  // ------------------------------------------------------------------------------------
  void test_lane_animation_follows_theme_swap()
  {
    AnimFixture fx;
    fx.root = scratch_root() / "anim_swap";
    std::filesystem::remove_all(fx.root);
    write_file(fx.root / "anim" / "a.gif",
               std::string{reinterpret_cast<const char*>(kGif2Frame), sizeof(kGif2Frame)});
    write_file(fx.root / "anim2" / "b.gif",
               std::string{reinterpret_cast<const char*>(kGif2Frame2x1), sizeof(kGif2Frame2x1)});
    write_file(fx.root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [
    { "theme_name": "anim", "random_weight": 1 },
    { "theme_name": "anim2", "random_weight": 1 } ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": { "anim": { "scan": "anim" }, "anim2": { "scan": "anim2" } }
})json"});
    fx.session =
        load_session_json((fx.root / "s.session.json").string(), fx.root.string(), fx.sidecar);
    fx.system = get_default_system();
    fx.bank = std::make_unique<ThemeBank>(fx.root.string(), fx.session, fx.system,
                                          fx.session.program_map().at("p"), fx.sidecar.theme_tiers);

    auto lane_theme = [&] { return fx.bank->debug_snapshot().slots[1].name; };
    auto theme_width = [](const std::string& name) -> uint32_t {
      return name == "anim" ? 1u : name == "anim2" ? 2u : 0u;
    };

    // The async pipeline between "the lane's theme changed" and "a fresh streamer for it
    // is buffered and installed" is a handful of async_update passes (evict stale next,
    // load, pump ~8 frames/pass into a 2-frame gif). 200 iterations is more than an
    // order of magnitude of headroom without weakening the assertion: the defect persists
    // for entire inter-swap periods (hundreds to thousands of iterations).
    const int kGrace = 200;

    std::string current_theme = lane_theme();
    int since_change = kGrace;  // the constructor's initial load is synchronous
    std::size_t lane_changes = 0;
    std::size_t sampled = 0;
    std::size_t foreign = 0;
    std::size_t honest_foreign = 0;
    // 32 swap attempts. Whether an attempt changes the PRIMARY lane's theme is the
    // shuffle's business (the incoming slot has to hold the other theme), so the
    // lane_changes >= 2 assertion below is a coin-flip property: at 8 attempts it
    // flaked at ~3.5%; at 32 the miss probability is ~1e-8, comfortably under this
    // file's flake budget.
    for (int i = 0; i < 16000; ++i) {
      fx.bank->async_update();
      fx.bank->advance_frames();
      // Paced so a settled window exists. The engine's own clock is ThemeBank's
      // playback interval, consumed from Director::update; this case calls the bank
      // directly and only needs the swaps to be far apart.
      if (i % 500 == 499) {
        fx.bank->change_themes();
      }

      const std::string now_theme = lane_theme();
      if (now_theme != current_theme) {
        current_theme = now_theme;
        ++lane_changes;
        since_change = 0;
      } else if (since_change < kGrace) {
        ++since_change;
      }

      const uint32_t want = theme_width(current_theme);
      // Strict at all times: "current theme or nothing" has no grace period.
      Image strict = fx.bank->get_current_theme_image(false);
      if (strict && strict.width() != want) {
        ++honest_foreign;
      }
      if (since_change < kGrace) {
        continue;
      }
      Image frame = fx.bank->get_animation(false);
      if (frame) {
        ++sampled;
        if (frame.width() != want) {
          ++foreign;
        }
      }
    }

    check(lane_changes >= 2, "the primary lane's theme changed at least twice (" +
                                 std::to_string(lane_changes) + ") -- otherwise this "
                                 "case proves nothing");
    check(sampled > 0, "frames were actually sampled outside the grace window (" +
                           std::to_string(sampled) + ")");
    check(foreign == 0,
          "settled well after a swap, a lane serves only its own theme's animation "
          "frames, never the outgoing theme's (foreign: " + std::to_string(foreign) +
              "/" + std::to_string(sampled) + ")");
    check(honest_foreign == 0,
          "get_current_theme_image never passes another theme's animation frame off as "
          "the lane's current theme (violations: " + std::to_string(honest_foreign) + ")");
  }
  // ------------------------------------------------------------------------------------
  // CASE 7 -- AN ANIM DRAW ON A GIF-LESS THEME HOLDS ONE STILL; IT DOES NOT RE-ROLL.
  //
  // Failure mode (reported live: slow_flash "randomly super ultra fast", a third speed
  // beyond the pattern's 64f and 8f cadences): the render side reads the animation lane
  // EVERY FRAME of an anim cut, and get_animation's stills fallback (case 4's never-black
  // rule) answered each read with a fresh get_still_image -- a shuffled random pick. On a
  // theme with no gifs, an `anim every 2nd` cut therefore strobed a new random still on
  // every single frame for 64 frames, and burned a recency slot per frame doing it. The
  // fix latches the substitute: it holds like a real animation would, until the next
  // change_animation request (one fresh still per anim cut) or a lane theme change.
  //
  // Three properties pinned, each against the specific way it broke or could break:
  //   A. stability -- no change_animation, no change: the substitute is frame-stable.
  //      (>= 2 resident stills is what makes this bite: with one still the old re-roll
  //      "re-picked" the same image and the strobe was invisible.)
  //   B. a latch held across a theme swap is invalidated by the lane's generation --
  //      the substitute must never show the OUTGOING theme once the lane has settled.
  //   C. a real gif outranks the substitute on a theme that has both.
  // ------------------------------------------------------------------------------------
  AnimFixture make_latch_fixture(const std::string& name, const std::string& enabled)
  {
    AnimFixture fx;
    fx.root = scratch_root() / name;
    std::filesystem::remove_all(fx.root);
    // "stills" (width 2) and "stills1" (width 1): gif-less themes, provenance readable
    // off Image::width() as everywhere else in this file. Three files each so the
    // anti-repeat shuffler has somewhere else to go -- see the case comment.
    for (int i = 0; i < 3; ++i) {
      write_png(fx.root / "stills" / ("s" + std::to_string(i) + ".png"), kPng2x1,
                sizeof(kPng2x1));
      write_png(fx.root / "stills1" / ("t" + std::to_string(i) + ".png"), kPng1x1,
                sizeof(kPng1x1));
    }
    // "mixed": one width-1 still plus the width-2 gif, so a substitute (1) and a real
    // animation frame (2) are distinguishable.
    write_png(fx.root / "mixed" / "m.png", kPng1x1, sizeof(kPng1x1));
    write_file(fx.root / "mixed" / "m.gif",
               std::string{reinterpret_cast<const char*>(kGif2Frame2x1),
                           sizeof(kGif2Frame2x1)});
    write_file(fx.root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [ )json"} +
                     enabled + R"json( ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": { "stills": { "scan": "stills" }, "stills1": { "scan": "stills1" },
                 "mixed": { "scan": "mixed" } }
})json");
    fx.session =
        load_session_json((fx.root / "s.session.json").string(), fx.root.string(), fx.sidecar);
    fx.system = get_default_system();
    fx.bank = std::make_unique<ThemeBank>(fx.root.string(), fx.session, fx.system,
                                          fx.session.program_map().at("p"), fx.sidecar.theme_tiers);
    return fx;
  }

  void test_anim_fallback_latch()
  {
    {
      // A. Stability, then one fresh substitute per change_animation.
      auto fx = make_latch_fixture("latch_hold",
                                   R"({ "theme_name": "stills", "random_weight": 1 })");
      Image first = fx.bank->get_animation(false);
      check(first && first.texture(),
            "a gif-less theme's anim fallback is drawable (otherwise this proves nothing)");

      // 128 frames, the way the renderer reads the lane during two 64f anim cuts. The
      // old code re-rolled the shuffler on every read; with three resident stills the
      // anti-repeat bookkeeping makes staying on one image essentially impossible.
      bool drifted = false;
      for (int i = 0; i < 128; ++i) {
        fx.bank->advance_frames();
        Image frame = fx.bank->get_animation(false);
        if (!frame || frame.texture() != first.texture()) {
          drifted = true;
        }
      }
      check(!drifted, "a still substituting for an animation is frame-stable -- it holds "
                      "like a real animation instead of strobing a new pick per frame");

      // change_animation ends the substitute's lifetime. The shuffle is random, so a
      // single attempt returning the same image is legitimate; bounded attempts keep
      // this a property, not a pick sequence (the file's no-seed rule).
      Image repick;
      int attempts = 0;
      for (; attempts < 10; ++attempts) {
        fx.bank->change_animation(false);
        fx.bank->advance_frames();
        repick = fx.bank->get_animation(false);
        if (repick && repick.texture() != first.texture()) {
          break;
        }
      }
      check(repick && repick.texture() != first.texture(),
            "change_animation re-picks the substitute (a fresh still per anim cut; took " +
                std::to_string(attempts + 1) + "/10 attempts)");
      Image held = fx.bank->get_animation(false);
      check(held && held.texture() == repick.texture(),
            "the re-picked substitute is itself latched, not the start of a re-roll");
    }
    {
      // B. Generation invalidation: the latch is held across theme swaps (get_animation
      // on every iteration, mirroring a pattern whose anim draws never stop), and once a
      // lane settles on a theme the substitute must be that theme's own content. The
      // pacing and grace-window logic mirror case 6, which explains the constants.
      auto fx = make_latch_fixture("latch_swap",
                                   R"({ "theme_name": "stills", "random_weight": 1 },)"
                                   R"({ "theme_name": "stills1", "random_weight": 1 })");
      auto lane_theme = [&] { return fx.bank->debug_snapshot().slots[1].name; };
      auto theme_width = [](const std::string& name) -> uint32_t {
        return name == "stills" ? 2u : name == "stills1" ? 1u : 0u;
      };
      const int kGrace = 200;
      std::string current_theme = lane_theme();
      int since_change = kGrace;
      std::size_t lane_changes = 0;
      std::size_t sampled = 0;
      std::size_t stale = 0;
      for (int i = 0; i < 16000; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        if (i % 500 == 499) {
          fx.bank->change_themes();
        }
        const std::string now_theme = lane_theme();
        if (now_theme != current_theme) {
          current_theme = now_theme;
          ++lane_changes;
          since_change = 0;
        } else if (since_change < kGrace) {
          ++since_change;
        }
        Image frame = fx.bank->get_animation(false);
        if (since_change >= kGrace && frame) {
          ++sampled;
          if (frame.width() != theme_width(current_theme)) {
            ++stale;
          }
        }
      }
      check(lane_changes >= 2, "the primary lane's theme changed at least twice (" +
                                   std::to_string(lane_changes) + ") -- otherwise this "
                                   "case proves nothing");
      check(sampled > 0, "substitutes were actually sampled outside the grace window (" +
                             std::to_string(sampled) + ")");
      check(stale == 0,
            "a substitute latched under the outgoing theme is invalidated when the "
            "lane's theme changes -- settled lanes serve their own stills (stale: " +
                std::to_string(stale) + "/" + std::to_string(sampled) + ")");
    }
    {
      // C. A real animation outranks the substitute. The AsyncStreamer constructor
      // fills its buffer synchronously, so the gif may be there from the first read;
      // the pump only covers the case where it is not.
      auto fx = make_latch_fixture("latch_mixed",
                                   R"({ "theme_name": "mixed", "random_weight": 1 })");
      bool gif_seen = false;
      for (int i = 0; i < 200 && !gif_seen; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        Image frame = fx.bank->get_animation(false);
        gif_seen = frame && frame.width() == 2;
      }
      check(gif_seen, "a theme with a real gif serves the gif to anim draws");
      std::size_t substituted = 0;
      for (int i = 0; i < 100; ++i) {
        fx.bank->async_update();
        fx.bank->advance_frames();
        Image frame = fx.bank->get_animation(false);
        if (!frame || frame.width() != 2) {
          ++substituted;
        }
      }
      check(substituted == 0,
            "once the real gif flows, the still substitute never fights it (substituted "
            "on " + std::to_string(substituted) + "/100 reads)");
    }
  }
  void test_failed_images_do_not_fill_the_cache()
  {
    auto broken = make_anim_fixture("failed_residency",
                                     R"({ "theme_name": "broken", "random_weight": 1 })");
    check(broken.bank->debug_snapshot().slots[1].loaded == 0,
          "a failed decode is not reported as a resident image");
    for (int i = 0; i < 1000; ++i) {
      broken.bank->async_update();
    }
    check(broken.bank->debug_snapshot().slots[1].loaded == 0,
          "an exhausted corrupt theme stays unloaded without retrying dead slots");
    check(broken.bank->change_themes(),
          "an exhausted corrupt theme does not block theme rotation");

    auto root = scratch_root() / "mixed_failed_residency";
    std::filesystem::create_directories(root);
    write_png(root / "healthy.png", kPng2x1, sizeof(kPng2x1));
    trance_pb::Session session;
    auto& theme = (*session.mutable_theme_map())["mixed"];
    theme.add_image_path("healthy.png");
    for (int i = 0; i < 16; ++i) {
      const auto path = "broken_" + std::to_string(i) + ".png";
      write_file(root / path, "corrupt image");
      theme.add_image_path(path);
    }
    auto& program = (*session.mutable_program_map())["p"];
    program.set_global_fps(120);
    auto* enabled = program.add_enabled_theme();
    enabled->set_theme_name("mixed");
    enabled->set_random_weight(1);
    auto system = get_default_system();
    system.set_image_cache_size(1);
    ThemeBank bank{root.string(), session, system, program};
    for (bool alternate : {false, true}) {
      const auto image = bank.get_current_theme_image(alternate);
      check(image && image.width() == kOwnWidth && image.texture(),
            "one usable image fills a one-image cache despite sixteen corrupt files");
    }
    std::size_t blank = 0;
    for (int i = 0; i < 2000; ++i) {
      bank.async_update();
      if (!bank.get_current_theme_image(false) || !bank.get_current_theme_image(true)) {
        ++blank;
      }
    }
    check(blank == 0,
          "cache reconciliation never evicts the only healthy image for a failed file");

    auto inherited = make_fixture("failed_tier_residency", 2, 1, 1,
                                   R"({ "theme_name": "media/own", "random_weight": 1 })");
    inherited.bank.reset();
    write_file(inherited.root / "media" / "own" / "o0.png", "corrupt image");
    write_file(inherited.root / "media" / "own" / "o1.png", "corrupt image");
    inherited.bank = std::make_unique<ThemeBank>(
        inherited.root.string(), inherited.session, inherited.system,
        inherited.session.program_map().at("p"), inherited.sidecar.theme_tiers);
    blank = 0;
    for (int i = 0; i < 2000; ++i) {
      inherited.bank->async_update();
      const auto image = inherited.bank->get_current_theme_image(false);
      if (!image || image.width() != kParentWidth) {
        ++blank;
      }
    }
    check(blank == 0, "an exhausted failed tier never starves the healthy inherited tier");
  }

  // The clock, the anti-repeat property, the empty-weight stay-put, and the two-pin
  // A/A reconciliation. None of these assert one random sequence. Director::update is
  // what asks for the swap once rotation_due() is true; if that call is removed, a
  // playing session never advances and this clock still becomes due -- the due check
  // is the predicate that call uses, and the swap loop below fails if change_themes
  // stops changing the queue when another theme has weight.
  void test_theme_rotation_policy()
  {
    auto fx = make_fixture("rotation", 2, 2, 8, enabled_theme_json(1, 1));
    check(fx.bank->rotation_status() ==
              "rotation=20s rotation_remaining_ms=20000 rotation_last=none",
          "a loaded program with no key starts at 20s (" + fx.bank->rotation_status() + ")");
    fx.bank->advance_rotation_ms(19999);
    check(!fx.bank->rotation_due(), "19999ms of playback is not due");
    fx.bank->advance_rotation_ms(1);
    check(fx.bank->rotation_due(), "20000ms of active playback is due");
    fx.bank->set_rotation(ThemeRotationClock::Mode::Timed, 20, 25);
    check(fx.bank->rotation_due(), "re-setting the same interval does not postpone the swap");
    fx.bank->note_rotation_waiting();
    check(fx.bank->rotation_due() &&
              fx.bank->rotation_status().find("rotation_last=waiting-on-cache") != std::string::npos,
          "a cache miss stays due (" + fx.bank->rotation_status() + ")");
    fx.bank->acknowledge_rotation();
    check(!fx.bank->rotation_due() &&
              fx.bank->rotation_status() ==
                  "rotation=20s rotation_remaining_ms=20000 rotation_last=advanced",
          "an accepted rotation starts a fresh interval (" + fx.bank->rotation_status() + ")");
    fx.bank->set_rotation(ThemeRotationClock::Mode::Off, 20, 25);
    fx.bank->advance_rotation_ms(100000);
    check(!fx.bank->rotation_due() &&
              fx.bank->rotation_status() ==
                  "rotation=off rotation_remaining_ms=0 rotation_last=off",
          "off is off (" + fx.bank->rotation_status() + ")");
    fx.bank->rotation_section_changed();
    check(!fx.bank->rotation_due(), "a section change does nothing while off");
    fx.bank->request_advance();
    check(fx.bank->advance_requested(), "next still asks for an advance while off");
    fx.bank->clear_advance_request();
    {
      auto& p = (*fx.session.mutable_program_map())["p"];
      p.set_theme_rotation_mode(trance_pb::Program_ThemeRotationMode_CHANCE);
      p.set_theme_rotation_chance(100);
      fx.bank->set_program(p);
      check(!fx.bank->rotation_due(), "chance waits for a section change");
      fx.bank->rotation_section_changed();
      check(fx.bank->rotation_due(), "100% advances on a section change");
      fx.bank->acknowledge_rotation();
      p.set_theme_rotation_chance(0);
      fx.bank->set_program(p);
      for (int i = 0; i < 1000; ++i) {
        fx.bank->rotation_section_changed();
      }
      check(!fx.bank->rotation_due(), "0% never advances and is still chance mode (" +
                                          fx.bank->rotation_status() + ")");
      p.set_theme_rotation_mode(trance_pb::Program_ThemeRotationMode_TIMED);
      fx.bank->set_program(p);
    }
    fx.bank->request_advance();
    check(fx.bank->advance_requested(), "next asks for the same advance the clock uses");
    fx.bank->clear_advance_request();
    check(!fx.bank->advance_requested(), "a finished advance clears the request");

    auto start = fx.bank->debug_snapshot();
    check(start.slots[1].valid && start.slots[2].valid &&
              start.slots[1].name != start.slots[2].name,
          "two weighted themes do not start on the same live pair");
    int swaps = 0;
    int repeats = 0;
    for (int i = 0; i < 40; ++i) {
      for (int u = 0; u < 20; ++u) {
        fx.bank->async_update();
      }
      if (!fx.bank->change_themes()) {
        continue;
      }
      auto snap = fx.bank->debug_snapshot();
      ++swaps;
      if (snap.slots[1].name == snap.slots[2].name || snap.slots[2].name == snap.slots[3].name) {
        ++repeats;
      }
    }
    check(swaps >= 5, "swaps landed often enough to see a repeat if the exclusion was gone (" +
                          std::to_string(swaps) + ")");
    check(repeats == 0, "consecutive queue entries differ while another theme has weight (" +
                            std::to_string(repeats) + ")");

    auto& program = (*fx.session.mutable_program_map())["p"];
    for (auto& theme : *program.mutable_enabled_theme()) {
      if (theme.theme_name() == "media") {
        theme.set_random_weight(99);
      } else {
        theme.set_random_weight(1);
      }
    }
    fx.bank->set_program(program);
    repeats = 0;
    swaps = 0;
    for (int i = 0; i < 30; ++i) {
      for (int u = 0; u < 20; ++u) {
        fx.bank->async_update();
      }
      if (!fx.bank->change_themes()) {
        continue;
      }
      auto snap = fx.bank->debug_snapshot();
      ++swaps;
      if (snap.slots[1].name == snap.slots[2].name || snap.slots[2].name == snap.slots[3].name) {
        ++repeats;
      }
    }
    check(swaps >= 5 && repeats == 0,
          "99 and 1 still alternate consecutive entries (swaps " + std::to_string(swaps) +
              ", repeats " + std::to_string(repeats) + ")");

    for (auto& theme : *program.mutable_enabled_theme()) {
      theme.set_random_weight(theme.theme_name() == "media" ? 1 : 0);
      theme.set_pinned(false);
    }
    fx.bank->set_program(program);
    int solo_swaps = 0;
    int solo_repeats = 0;
    int solo_other = 0;
    for (int i = 0; i < 12; ++i) {
      for (int u = 0; u < 20; ++u) {
        fx.bank->async_update();
      }
      if (!fx.bank->change_themes()) {
        continue;
      }
      ++solo_swaps;
      auto snap = fx.bank->debug_snapshot();
      if (snap.slots[3].name != "media") {
        ++solo_other;
      }
      if (snap.slots[3].name == "media" && snap.slots[2].name == "media") {
        ++solo_repeats;
      }
    }
    check(solo_swaps >= 3 && solo_other == 0 && solo_repeats >= 1,
          "one positive-weight theme may repeat (" + std::to_string(solo_repeats) + "/" +
              std::to_string(solo_swaps) + ", other " + std::to_string(solo_other) + ")");

    const auto occupied = fx.bank->debug_snapshot().slots[3].name;
    for (auto& theme : *program.mutable_enabled_theme()) {
      theme.set_random_weight(0);
      theme.set_pinned(false);
    }
    fx.bank->set_program(program);
    check(!fx.bank->swaps_to_match_theme(), "an empty pool does not schedule corrective swaps");
    int refused = 0;
    for (int i = 0; i < 8; ++i) {
      for (int u = 0; u < 20; ++u) {
        fx.bank->async_update();
      }
      if (!fx.bank->change_themes()) {
        ++refused;
      }
    }
    check(refused == 8 && fx.bank->debug_snapshot().slots[3].name == occupied,
          "zero weights do not advance onto a disabled theme");
    int blank = 0;
    for (int i = 0; i < 400; ++i) {
      fx.bank->async_update();
      if (!fx.bank->get_current_theme_image(false)) {
        ++blank;
      }
    }
    check(blank == 0, "an empty pool does not evict the themes the queue is holding");
    fx.bank->advance_rotation_ms(20000);
    fx.bank->note_rotation_empty();
    check(fx.bank->rotation_due() &&
              fx.bank->rotation_status().find("rotation_last=empty-pool") != std::string::npos,
          "an empty pool stays due (" + fx.bank->rotation_status() + ")");

    auto pinned = make_fixture("rotation_pin", 2, 2, 8, enabled_theme_json(1, 1));
    auto& pin_program = (*pinned.session.mutable_program_map())["p"];
    for (auto& theme : *pin_program.mutable_enabled_theme()) {
      theme.set_pinned(theme.theme_name() == "media");
      if (theme.theme_name() == "media") {
        theme.set_random_weight(0);
      }
    }
    pinned.bank->set_program(pin_program);
    for (int i = 0; i < 40 && pinned.bank->swaps_to_match_theme(); ++i) {
      for (int u = 0; u < 30; ++u) {
        pinned.bank->async_update();
      }
      pinned.bank->change_themes();
    }
    auto saved = pinned.bank->debug_snapshot();
    const bool saved_pair =
        (saved.slots[1].name == "media" && saved.slots[2].name == "media/own") ||
        (saved.slots[1].name == "media/own" && saved.slots[2].name == "media");
    check(!pinned.bank->swaps_to_match_theme() && saved_pair &&
              (saved.slots[2].name == "media" ? saved.slots[3].name == "media/own"
                                              : saved.slots[3].name == "media"),
          "a saved solo stays resident and the other slot is the weighted partner");

    for (auto& theme : *pin_program.mutable_enabled_theme()) {
      if (theme.theme_name() == "media") {
        theme.set_random_weight(7);
      }
    }
    pinned.bank->set_program(pin_program);
    auto err = pinned.bank->set_runtime_theme_pin({"media"});
    check(err.empty(), "single runtime pin accepted (" + err + ")");
    uint32_t listed_weight = 0;
    for (const auto& row : pinned.bank->list_themes()) {
      if (row.name == "media") {
        listed_weight = row.weight;
      }
    }
    check(listed_weight == 7,
          "themes reports the configured weight under a runtime pin (" +
              std::to_string(listed_weight) + ")");
    for (int i = 0; i < 40 && pinned.bank->swaps_to_match_theme(); ++i) {
      for (int u = 0; u < 30; ++u) {
        pinned.bank->async_update();
      }
      pinned.bank->change_themes();
    }
    auto solo = pinned.bank->debug_snapshot();
    check(!pinned.bank->swaps_to_match_theme() && solo.slots[1].name == "media" &&
              solo.slots[2].name == "media" && solo.slots[3].name == "media",
          "one runtime pin occupies both live slots and the prefetched next");
    err = pinned.bank->set_runtime_theme_pin({"media", "media/own"});
    check(err.empty(), "two-pin accepted (" + err + ")");
    check(pinned.bank->swaps_to_match_theme() != 0,
          "A/A is not already the pair when two distinct themes are pinned");
    for (int i = 0; i < 40 && pinned.bank->swaps_to_match_theme(); ++i) {
      for (int u = 0; u < 30; ++u) {
        pinned.bank->async_update();
      }
      pinned.bank->change_themes();
    }
    auto pair = pinned.bank->debug_snapshot();
    const bool live_pair = pair.slots[1].name != pair.slots[2].name &&
                           (pair.slots[1].name == "media" || pair.slots[1].name == "media/own") &&
                           (pair.slots[2].name == "media" || pair.slots[2].name == "media/own");
    const bool next_pair = pair.slots[2].name != pair.slots[3].name &&
                           (pair.slots[3].name == "media" || pair.slots[3].name == "media/own");
    check(!pinned.bank->swaps_to_match_theme() && live_pair && next_pair,
          "two pins repair a stale next into exactly that pair");
  }

  // One own gif (2x1) inheriting twenty (1x1), weighted 4:1. A pick over the merged pool
  // plays the own gif about 5% of the time. All files last equally long, so the share of
  // frames is the share of picks.
  void test_inherited_animation_weights()
  {
    AnimFixture fx;
    fx.root = scratch_root() / "anim_weights";
    std::filesystem::remove_all(fx.root);
    for (int i = 0; i < 20; ++i) {
      write_file(fx.root / "media" / ("p" + std::to_string(i) + ".gif"),
                 std::string{reinterpret_cast<const char*>(kGif2Frame), sizeof(kGif2Frame)});
    }
    write_file(fx.root / "media" / "own" / "o.gif",
               std::string{reinterpret_cast<const char*>(kGif2Frame2x1), sizeof(kGif2Frame2x1)});
    write_file(fx.root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [
    { "theme_name": "media/own", "random_weight": 4 },
    { "theme_name": "media", "random_weight": 1 } ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": {
    "media": { "scan": "media" },
    "media/own": { "scan": { "dir": "media/own", "inherit": true } }
  }
})json"});
    fx.session =
        load_session_json((fx.root / "s.session.json").string(), fx.root.string(), fx.sidecar);
    fx.system = get_default_system();
    fx.bank = std::make_unique<ThemeBank>(
        fx.root.string(), fx.session, fx.system, fx.session.program_map().at("p"),
        fx.sidecar.theme_tiers, fx.sidecar.text_tiers, fx.sidecar.animation_tiers,
        fx.sidecar.audio_tiers);
    const bool lane = fx.bank->debug_snapshot().slots[1].name != "media/own";
    int own = 0, frames = 0;
    for (int i = 0; i < 60000; ++i) {
      fx.bank->async_update();
      fx.bank->change_animation(lane);
      fx.bank->advance_frames();
      if (auto frame = fx.bank->get_animation(lane)) {
        ++frames;
        own += frame.width() == kOwnWidth;
      }
    }
    const double share = frames ? double(own) / frames : 0.;
    check(share > .7 && share < .9,
          "inherited animations follow 4:1 weights, not file counts: " + std::to_string(share));
  }

  // Text and audio come from theme files listed in a real session, so the spans are the
  // loader's own. 1 own entry against 100 inherited: an unweighted pick gives own ~1%.
  // The player's arrangement: a small start, then a loader thread with its own context that
  // fills the cache and uploads what it loads.
  void test_loader_thread()
  {
    auto fx = make_fixture("loader_thread", 6, 6, 12,
                           enabled_theme_json(1, 1));
    ThemeLoadOptions options;
    options.initial_images = 2;
    ThemeBank bank{fx.root.string(), fx.session, fx.system, fx.session.program_map().at("p"),
                   fx.sidecar.theme_tiers, {}, {}, {}, options};
    auto slots = bank.debug_snapshot().slots;
    check(slots[1].loaded == 2 && slots[2].loaded == 2 && slots[3].loaded <= 2,
          "a limited start decodes only the first stills of the live themes");
    check(bool(bank.get_image(false)) && bool(bank.get_image(true)),
          "and both lanes can already draw");

    auto* render_context = sf::Context::getActiveContext();
    sf::Context loader_context;
    check(loader_context.setActive(false) &&
              const_cast<sf::Context*>(render_context)->setActive(true),
          "a second context is available for the loader");
    auto on_loader = [&](int updates, bool begin) {
      std::thread{[&] {
        (void) loader_context.setActive(true);
        if (begin) {
          bank.begin_loader_uploads();
        }
        for (int i = 0; i < updates; ++i) {
          bank.async_update();
        }
        (void) loader_context.setActive(false);
      }}.join();
    };
    on_loader(1, true);
    // Confirms the shared context; until then nothing may rely on the loader's textures.
    bank.advance_frames();
    on_loader(100, false);
    slots = bank.debug_snapshot().slots;
    check(slots[1].loaded == 6 && slots[2].loaded == 6 && slots[3].loaded == 6,
          "the loader thread fills the rest of the cache");

    // The render context has to see what the loader's context uploaded, at the right size.
    bool all_present = true;
    std::set<uint32_t> textures;
    for (int i = 0; i < 40; ++i) {
      const auto image = bank.get_image(i % 2);
      GLint width = 0;
      glBindTexture(GL_TEXTURE_2D, image.texture());
      glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
      all_present &= image && width == GLint(image.width()) && !image.pixels();
      textures.insert(image.texture());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    check(all_present && textures.size() > 4,
          "textures uploaded by the loader thread are drawable on the render thread");
  }

  void test_text_and_audio_selection()
  {
    std::cout << "text and audio pools\n";
    const auto root = scratch_root() / "text_audio";
    std::filesystem::remove_all(root);
    write_file(root / "media/own/own.txt", "OWN\n");
    write_file(root / "media/own/own.wav", "x");
    std::string lines;
    for (int i = 0; i < 100; ++i) {
      lines += "PARENT" + std::to_string(i) + "\n";
      write_file(root / "media" / ("p" + std::to_string(i) + ".wav"), "x");
    }
    write_file(root / "media/parent.txt", lines);
    write_file(root / "s.session.json", std::string{R"json({
  "format": "trance-session", "format_version": 1,
  "first_playlist_item": "main",
  "playlist": { "main": { "standard": { "program": "p" } } },
  "program_map": { "p": { "global_fps": 120, "enabled_theme": [
    { "theme_name": "media/own", "random_weight": 4 },
    { "theme_name": "media", "random_weight": 1 } ] } },
  "theme_scan_root": { "dir": ".", "auto_rescan": false },
  "theme_map": {
    "media": { "scan": "media" },
    "media/own": { "scan": { "dir": "media/own", "inherit": true } }
  }
})json"});
    SessionJsonSidecar sidecar;
    auto session = load_session_json((root / "s.session.json").string(), root.string(), sidecar);
    ThemeBank bank{root.string(), session, get_default_system(), session.program_map().at("p"),
                   sidecar.theme_tiers, sidecar.text_tiers, sidecar.animation_tiers,
                   sidecar.audio_tiers};

    const bool lane = bank.debug_snapshot().slots[1].name != "media/own";
    int own_text = 0, own_hero = 0, own_audio = 0;
    const int picks = 10000;
    for (int i = 0; i < picks; ++i) {
      own_text += bank.get_text(lane, false) == "OWN";
      own_hero += bank.get_text(lane, true) == "OWN";
      own_audio += bank.get_audio(lane).find("own.wav") != std::string::npos;
    }
    auto near_80 = [&](int n) { return n > picks * 74 / 100 && n < picks * 86 / 100; };
    check(near_80(own_text), "caption text follows 4:1 weights: " + std::to_string(own_text));
    check(near_80(own_hero), "main text follows 4:1 weights: " + std::to_string(own_hero));
    check(near_80(own_audio), "audio follows 4:1 weights: " + std::to_string(own_audio));

    bank.set_pinned_text({"red", "blue fish", "green"});
    check(bank.get_text(false, false) == "red", "a caption before any main text shows entry one");
    bool order = true, echo = true;
    for (const auto* expected : {"red", "blue fish", "green", "red"}) {
      order &= bank.get_text(false, true) == expected;
      for (int i = 0; i < 16; ++i) {
        echo &= bank.get_text(true, false) == expected;
      }
    }
    check(order, "pinned main text starts at entry one and visits each in order");
    check(echo, "captions echo the pinned entry without advancing it");
    bank.set_pinned_text({"new first", "new second"});
    check(bank.get_text(false, true) == "new first", "a new pin restarts at its first entry");
  }
} // namespace

int main(int argc, char** argv)
{
  if (argc == 2 && std::string{argv[1]} == "--headless") {
    test_text_and_audio_selection();
    return g_fail ? 1 : 0;
  }
  // A GL CONTEXT is all ThemeBank needs -- no window. get_image -> do_video_upload ->
  // Image::ensure_texture_uploaded issues glGenTextures/glTexImage2D against whatever
  // context is current, and nothing in this test draws.
  sf::Context context;
  if (!context.setActive(true) || !glGetString(GL_VERSION)) {
    std::cout << "\n"
              << "############################################################\n"
              << "## SKIPPED: theme_bank_test needs a current OpenGL context\n"
              << "## and none could be created here (headless / GPU-less box).\n"
              << "## NOTHING WAS TESTED. Run this on a machine with a GPU, or\n"
              << "## exclude it deliberately with `ctest -LE gpu`.\n"
              << "############################################################\n";
    return 0;
  }

  test_cache_residency();
  test_tier_mix_with_unequal_sizes();
  test_weight_change_moves_the_mix();
  test_animations_stay_in_their_theme();
  test_theme_change_is_detectable();
  test_inherited_animation_weights();
  test_lane_animation_follows_theme_swap();
  test_anim_fallback_latch();
  test_failed_images_do_not_fill_the_cache();
  test_theme_rotation_policy();
  test_loader_thread();

  if (g_fail) {
    std::cout << g_fail << " check(s) failed\n";
    return 1;
  }
  std::cout << "all checks passed\n";
  return 0;
}
